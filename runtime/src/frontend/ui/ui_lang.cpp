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

// 3DS-specific strings and canonical glossary overrides (aligned with docs/glossaire-i18n.md;
// all Japanese glyphs verified against the embedded Noto Sans JP subset in fonts_embedded.h).
constexpr ExtraText kExtra[] = {
    // Status & navigation
    {"Playing", "En jeu", "In gioco", "プレイ中"},
    {"Paused", "En pause", "In pausa", "一時停止中"},
    {"Resume", "Reprendre", "Riprendi", "再開"},
    {"Restart", "Redémarrer", "Riavvia", "再起動"},
    {"Quit", "Quitter", "Esci", "終了"},
    {"Display", "Affichage", "Schermo", "表示"},
    {"Sound", "Son", "Audio", "サウンド"},
    {"Controls", "Commandes", "Comandi", "操作"},
    {"General", "Général", "Generale", "一般"},
    {"Auto", "Auto", "Auto", "自動"},
    {"On", "Activé", "Attivo", "オン"},
    {"Off", "Désactivé", "Disattivo", "オフ"},
    {"Clear", "Effacer", "Cancella", "クリア"},
    {"Navigate", "Naviguer", "Naviga", "移動"},
    {"Confirm", "Valider", "Seleziona", "選択"},
    {"Back", "Retour", "Indietro", "戻る"},
    {"Arrows", "Flèches", "Frecce", "上下左右"},
    {"Enter", "Entrée", "Invio", "Enter"},
    {"D-Pad", "Croix", "Croce", "十字キー"},
    {"3DS BUTTONS", "BOUTONS 3DS", "PULSANTI 3DS", "3DSボタン"},

    // Canonical display labels (glossaire-i18n.md)
    {"Fullscreen", "Plein écran", "Schermo intero", "フルスクリーン"},
    {"VSync", "Synchro verticale", "VSync", "垂直同期"},
    {"Widescreen", "Écran large", "Schermo panoramico", "ワイドスクリーン"},
    {"Screen layout", "Disposition des écrans", "Disposizione degli schermi", "画面レイアウト"},
    {"Hybrid", "Hybride", "Ibrido", "ハイブリッド"},
    {"Stacked", "Empilés", "Sovrapposti", "上下"},
    {"Side by side", "Côte à côte", "Affiancati", "左右"},
    {"Single screen", "Un seul écran", "Schermo singolo", "1画面"},
    {"Swap screens", "Inverser les écrans", "Scambia schermi", "画面を入れ替え"},
    {"Small screen", "Petit écran", "Schermo piccolo", "小画面"},
    {"3D resolution", "Résolution 3D", "Risoluzione 3D", "3D解像度"},
    {"Original 3DS", "3DS d'origine", "3DS originale", "3DSオリジナル"},
    {"Screen filter", "Filtre d'écran", "Filtro schermo", "画面フィルター"},
    {"Pixel", "Pixel", "Pixel", "ピクセル"},
    {"Smooth", "Lissé", "Morbido", "スムース"},
    {"Sharp", "Net", "Nitido", "シャープ"},
    {"Renderer", "Moteur de rendu", "Motore di rendering", "レンダラー"},
    {"HUD size", "Taille du HUD", "Dimensione HUD", "HUDサイズ"},
    {"Camera zoom", "Zoom caméra", "Zoom telecamera", "カメラズーム"},

    // 3DS Display option descriptions
    {"Widens the top screen's 3D view; Auto picks 16:10, 16:9, 21:9 or Off from your screen's shape.",
     "Élargit la 3D de l'écran supérieur ; Auto choisit 16:10, 16:9, 21:9 ou Désactivé selon la forme de ton écran.",
     "Allarga il 3D dello schermo superiore; Auto sceglie 16:10, 16:9, 21:9 o Disattivo in base allo schermo.",
     "上画面の3D表示を広げます。自動は画面の形から16:10、16:9、21:9、オフを選びます。"},
    {"How the two 3DS screens share the window: Hybrid adapts to each scene, or choose Stacked, Side by side or Single screen.",
     "Façon d'afficher les deux écrans 3DS : Hybride s'adapte à chaque scène, ou choisis Empilés, Côte à côte ou Un seul écran.",
     "Come i due schermi 3DS si dividono la finestra: Ibrido si adatta alla scena, oppure Sovrapposti, Affiancati o Schermo singolo.",
     "2つの3DS画面の配置です。ハイブリッドは状況に合わせて自動配置し、上下、左右、1画面も選べます。"},
    {"Shows the second screen as a movable inset in Hybrid and Single screen layouts.",
     "Affiche le second écran en petit par-dessus en mode Hybride ou Un seul écran.",
     "Mostra il secondo schermo come riquadro spostabile in modalità Ibrido o Schermo singolo.",
     "ハイブリッドや1画面で、もう一方の画面を小画面として重ねて表示します。"},
    {"Internal 3D resolution: Original 3DS is 400 × 240, higher choices multiply it for a sharper image.",
     "Résolution interne de la 3D : 3DS d'origine correspond à 400 × 240 ; les choix suivants la multiplient pour plus de finesse.",
     "Risoluzione interna del 3D: 3DS originale è 400 × 240; le opzioni superiori la moltiplicano per un'immagine più nitida.",
     "3Dの解像度です。3DSオリジナルは400 × 240で、大きい値ほど高解像度になります。"},
    {"How the picture is enlarged: Pixel keeps sharp squares, Smooth blurs slightly, Sharp stays crisp at any size, LCD adds a subtle pixel grid.",
     "Méthode d'agrandissement : Pixel garde des pixels nets, Lissé adoucit légèrement, Net reste propre à toute taille, LCD ajoute une fine grille d'écran.",
     "Come viene ingrandita l'immagine: Pixel mantiene pixel netti, Morbido sfuma leggermente, Nitido resta pulito a ogni dimensione, LCD aggiunge una griglia pixel.",
     "画面の拡大方法です。ピクセルはくっきり、スムースはなめらか、シャープはどのサイズでも均一、LCDは画面の格子を加えます。"},
    {"Draws in-between frames on the GPU renderer so 30 fps 3D scenes move at 60 fps.",
     "Ajoute des images intermédiaires avec le moteur GPU pour fluidifier les scènes 3D de 30 à 60 i/s.",
     "Genera fotogrammi intermedi sul motore GPU per rendere fluide le scene 3D da 30 a 60 fps.",
     "GPUレンダラーで30 fpsの3D画面を60 fps表示にします。"},
    {"Size of 2D dialogue boxes and overlays on the top screen in widescreen.",
     "Taille des boîtes de dialogue et éléments 2D sur l'écran supérieur en écran large.",
     "Dimensione dei riquadri di dialogo e degli elementi 2D sullo schermo superiore in schermo panoramico.",
     "ワイドスクリーン時に上画面の2D表示やメッセージのサイズを変えます。"},
    {"Pulls the 3D camera back in widescreen to show more of the scene.",
     "Recule légèrement la caméra 3D en écran large pour montrer plus de terrain.",
     "Allontana leggermente la telecamera 3D in schermo panoramico per mostrare più scena.",
     "ワイドスクリーン時に3Dカメラを後ろに下げて広く表示します。"},
    {"With the mouse: drag the small screen with the right button to place it, turn the wheel over it to resize it, and double-click it with the right button to put it back at its default place and size.",
     "À la souris : fais glisser le petit écran avec le bouton droit pour le placer, tourne la molette dessus pour changer sa taille, et double-clique dessus avec le bouton droit pour le remettre à sa place et à sa taille de base.",
     "Con il mouse: trascina lo schermo piccolo con il tasto destro per spostarlo, gira la rotella sopra di esso per ridimensionarlo e fai doppio clic con il tasto destro per riportarlo alla posizione e alla dimensione iniziali.",
     "マウス操作：右ボタンで小画面をドラッグして移動、上でホイールを回してサイズ変更、右ボタンでダブルクリックすると元の位置とサイズに戻ります。"},
    {"In use: ", "Utilisé : ", "In uso: ", "使用中："},
    {"Graphics API used when the game starts; Auto picks Vulkan or Direct3D 12 when available. Takes effect on restart.",
     "API graphique utilisée au démarrage : Auto choisit Vulkan ou Direct3D 12 si disponible. Pris en compte au redémarrage.",
     "API grafica usata all'avvio: Auto sceglie Vulkan o Direct3D 12 se disponibile. Attiva al riavvio.",
     "起動時に使うグラフィックスAPIです。自動はVulkanまたはDirect3D 12を選びます。再起動後に反映されます。"},

    // Sound labels & descriptions
    {"Volume", "Volume", "Volume", "音量"},
    {"Mute", "Couper le son", "Muto", "ミュート"},
    {"Mute when unfocused", "Couper le son hors de la fenêtre", "Disattiva audio in background", "バックグラウンドでミュート"},
    {"Mono audio", "Son mono", "Audio mono", "モノラルサウンド"},
    {"Mixes left and right sound channels into mono.",
     "Mélange les canaux gauche et droit en un seul canal mono.",
     "Combina i canali audio sinistro e destro in mono.",
     "左右の音をまとめてモノラルにします。"},
    {"Audio buffering", "Mémoire tampon audio", "Buffer audio", "オーディオバッファ"},
    {"Audio buffer size: choose High if you hear crackles on a busy PC.",
     "Taille du tampon audio : choisis Élevé si tu entends des craquements sur un PC chargé.",
     "Dimensione del buffer audio: scegli Alto se senti crepitii quando il PC è carico.",
     "音のバッファサイズです。PCが重いときに音が切れるときは高を選びます。"},
    {"Low", "Faible", "Basso", "低"},
    {"Normal", "Normal", "Normale", "通常"},
    {"High", "Élevé", "Alto", "高"},

    // Controls labels & descriptions
    {"Button icons", "Icônes des boutons", "Icone dei pulsanti", "ボタンアイコン"},
    {"Keyboard", "Clavier", "Tastiera", "キーボード"},
    {"Controller", "Manette", "Controller", "コントローラー"},
    {"Gamepad", "Manette", "Controller", "コントローラー"},
    {"Shortcuts", "Raccourcis", "Scorciatoie", "ショートカット"},
    {"Reset controls", "Réinitialiser les commandes", "Ripristina comandi", "操作をリセット"},
    {"Press a key or Esc to cancel…", "Appuie sur une touche (Échap pour annuler)…",
     "Premi un tasto (Esc per annullare)…", "キーを押してください（Escでキャンセル）…"},
    {"Press a button or Esc to cancel…", "Appuie sur un bouton (Échap pour annuler)…",
     "Premi un pulsante (Esc per annullare)…", "ボタンを押してください（Escでキャンセル）…"},
    {"Click a binding to change it, or Clear to remove it.",
     "Clique sur une touche pour la modifier, ou sur Effacer pour la retirer.",
     "Fai clic su un comando per cambiarlo, oppure su Cancella per rimuoverlo.",
     "設定を選ぶと変更でき、クリアで割り当てを消せます。"},
    {"Circle Pad Up", "Pad circulaire haut", "Pad scorrevole su", "スライドパッド上"},
    {"Circle Pad Down", "Pad circulaire bas", "Pad scorrevole giù", "スライドパッド下"},
    {"Circle Pad Left", "Pad circulaire gauche", "Pad scorrevole sinistra", "スライドパッド左"},
    {"Circle Pad Right", "Pad circulaire droite", "Pad scorrevole destra", "スライドパッド右"},
    {"D-Pad Up", "Croix haut", "Croce su", "十字キー上"},
    {"D-Pad Down", "Croix bas", "Croce giù", "十字キー下"},
    {"D-Pad Left", "Croix gauche", "Croce sinistra", "十字キー左"},
    {"D-Pad Right", "Croix droite", "Croce destra", "十字キー右"},
    {"Pause menu", "Menu pause", "Menu pausa", "ポーズメニュー"},
    {"Screenshot", "Capture d'écran", "Screenshot", "スクリーンショット"},
    {"Opens or closes the pause menu.",
     "Ouvre ou ferme le menu pause.",
     "Apre o chiude il menu pausa.",
     "ポーズメニューを開きます（もう一度押すと戻ります）。"},
    {"Switches between windowed mode and fullscreen.",
     "Bascule entre le mode fenêtre et le plein écran.",
     "Alterna tra modalità finestra e schermo intero.",
     "ウィンドウ表示とフルスクリーンを切り替えます。"},
    {"Saves a PNG screenshot of the game window.",
     "Enregistre une capture d'écran PNG de la fenêtre de jeu.",
     "Salva uno screenshot PNG della finestra di gioco.",
     "ゲーム画面のスクリーンショットをPNGで保存します。"},

    // General labels & descriptions
    {"Interface language", "Langue de l'interface", "Lingua dell'interfaccia", "表示言語"},
    {"The pause menu's language; the game's own text stays in the cartridge's language.",
     "La langue du menu pause ; le texte du jeu reste dans la langue de la cartouche.",
     "La lingua del menu pausa; il testo del gioco resta nella lingua della cartuccia.",
     "ポーズメニューの言語。ゲーム本来の文章はカートリッジの言語のままです。"},
    {"Console language", "Langue de la console 3DS", "Lingua console 3DS", "3DS本体言語"},
    {"Language reported to European 3DS cartridges. Takes effect on restart.",
     "Langue indiquée aux cartouches 3DS européennes. Pris en compte au redémarrage.",
     "Lingua comunicata alle cartucce 3DS europee. Attiva al riavvio.",
     "ヨーロッパ版3DSカートリッジで使う本体言語です。再起動後に反映されます。"},
    {"Achievement notifications", "Notifications de succès", "Notifiche obiettivi", "実績通知"},
    {"Takes effect on restart", "Pris en compte au redémarrage", "Attivo al riavvio", "再起動後に反映"},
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
