#include "browser_shell_state.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <ctime>

extern "C" int snprintf(char* dest, size_t size, const char* format, ...);

namespace {

struct LangKV {
    char key[48];
    char val[192];
};

static const int kMaxLangKeys = 160;
static LangKV g_lang_table[kMaxLangKeys];
static int g_lang_count = 0;

struct BuiltinDefault {
    const char* key;
    const char* tr;
    const char* en;
    const char* es;
    const char* ar;
};

static const BuiltinDefault kDefaults[] = {
    { "lang_name", "Türkçe", "English", "Español", "العربية" },
    { "tab_home", "Ana Sayfa", "Home", "Inicio", "الرئيسية" },
    { "tab_new", "Yeni Sekme", "New Tab", "Nueva Pestaña", "تبويب جديد" },
    { "tab_suspended", "Uyutuldu", "Suspended", "Suspendida", "معلّق" },
    { "url_placeholder", "Ara veya web adresi yaz...", "Search or type web address...", "Buscar o escribir dirección web...", "ابحث أو اكتب عنوان ويب..." },
    { "btn_back", "Geri", "Back", "Atrás", "رجوع" },
    { "btn_forward", "İleri", "Forward", "Adelante", "تقدم" },
    { "btn_reload", "Yenile", "Reload", "Recargar", "تحديث" },
    { "btn_home", "Ana Sayfa", "Home", "Inicio", "الرئيسية" },
    { "btn_fullscreen", "Tam Ekran", "Fullscreen", "Pantalla Completa", "ملء الشاشة" },
    { "btn_settings", "Ayarlar", "Settings", "Ajustes", "الإعدادات" },
    { "btn_history", "Geçmiş", "History", "Historial", "السجل" },
    { "btn_downloads", "İndirmeler", "Downloads", "Descargas", "التنزيلات" },
    { "btn_clipboard", "Pano", "Clipboard", "Portapapeles", "الحافظة" },
    { "btn_ram_purge", "RAM Temizle", "Free RAM", "Liberar RAM", "تفريغ RAM" },
    { "settings_title", "Ayarlar", "Settings", "Ajustes", "الإعدادات" },
    { "set_language", "Dil", "Language", "Idioma", "اللغة" },
    { "set_search_engine", "Arama Motoru", "Search Engine", "Motor de Búsqueda", "محرك البحث" },
    { "set_memory_mode", "Bellek Modu", "Memory Mode", "Modo de Memoria", "وضع الذاكرة" },
    { "set_memory_value", "Tek Aktif Sekme (Otomatik Uyut)", "1 Active Tab (Auto-Suspend)", "1 Pestaña Activa (Auto-Suspender)", "تبويب نشط واحد (تعليق تلقائي)" },
    { "set_javascript", "JavaScript", "JavaScript", "JavaScript", "جافا سكريبت" },
    { "set_fullscreen", "Tam Ekran Modu", "Fullscreen Mode", "Pantalla Completa", "وضع ملء الشاشة" },
    { "set_user_agent", "Site Görünümü (User-Agent)", "Site View (User-Agent)", "Vista del Sitio (User-Agent)", "عرض الموقع (User-Agent)" },
    { "val_ua_desktop", "Masaüstü (Desktop)", "Desktop", "Escritorio", "سطح المكتب" },
    { "val_ua_mobile", "Mobil (Mobile)", "Mobile", "Móvil", "الجوال" },
    { "set_clear_data", "Çerezleri ve Depolamayı Temizle", "Clear Cookies & Storage", "Borrar Cookies y Datos", "مسح ملفات الارتباط والبيانات" },
    { "set_home_url", "Ana Sayfa URL", "Home Page URL", "Página de Inicio", "رابط الصفحة الرئيسية" },
    { "set_theme", "Tema", "Theme", "Tema", "المظهر" },
    { "val_theme_dark", "Karanlık (Deep Space)", "Dark (Deep Space)", "Oscuro (Deep Space)", "داكن (Deep Space)" },
    { "val_theme_light", "Aydınlık (Daylight)", "Light (Daylight)", "Claro (Daylight)", "فاتح (Daylight)" },
    { "set_accent", "Vurgu Rengi", "Accent Color", "Color de Acento", "لون التمييز" },
    { "set_bar_pos", "Adres Çubuğu Konumu", "Address Bar Position", "Posición de Barra", "موضع شريط العنوان" },
    { "val_bar_top", "Üstte", "Top", "Arriba", "أعلى" },
    { "val_bar_bottom", "Altta", "Bottom", "Abajo", "أسفل" },
    { "set_zoom", "Sayfa Büyüklüğü", "Page Zoom", "Zoom de Página", "تكبير الصفحة" },
    { "set_ui_scale", "Arayüz Büyüklüğü", "UI Scale", "Escala de Interfaz", "حجم الواجهة" },
    { "set_wallpaper", "Ana Sayfa Arkaplanı", "Home Wallpaper", "Fondo de Inicio", "خلفية الرئيسية" },
    { "set_cursor", "İmleç Şablonu", "Cursor Template", "Estilo de Cursor", "شكل المؤشر" },
    { "set_3p_cookies", "Üçüncü Taraf Çerezler", "Third-Party Cookies", "Cookies de Terceros", "ملفات ارتباط الطرف الثالث" },
    { "val_3p_allow", "İzin Ver", "Allow All", "Permitir Todo", "السماح للكل" },
    { "val_3p_block", "3. Tarafı Engelle", "Block 3rd-Party", "Bloquear Terceros", "حظر الطرف الثالث" },
    { "val_3p_block_all", "Tümünü Engelle", "Block All", "Bloquear Todo", "حظر الكل" },
    { "set_warn_http", "Güvensiz Sitelerde Uyar (HTTP)", "Warn on Insecure Sites (HTTP)", "Avisar en Sitios Inseguros (HTTP)", "التحذير في المواقع غير الآمنة (HTTP)" },
    { "val_on", "Açık", "Enabled", "Activado", "مفعّل" },
    { "val_off", "Kapalı", "Disabled", "Desactivado", "معطّل" },
    { "val_cleared", "Temizlendi!", "Cleared!", "¡Borrado!", "تم المسح!" },
    { "val_purged", "Sekmeler kapatıldı & RAM temizlendi!", "All tabs closed & RAM freed!", "¡Pestañas cerradas y RAM liberada!", "تم إغلاق التبويبات وتفريغ RAM!" },
    { "ctx_copy", "Kopyala", "Copy", "Copiar", "نسخ" },
    { "ctx_paste", "Yapıştır", "Paste", "Pegar", "لصق" },
    { "ctx_select_all", "Tümünü Seç", "Select All", "Seleccionar Todo", "تحديد الكل" },
    { "ctx_open_new_tab", "Yeni Sekmede Aç", "Open in New Tab", "Abrir en Nueva Pestaña", "فتح في تبويب جديد" },
    { "ctx_copy_link", "Bağlantıyı Kopyala", "Copy Link", "Copiar Enlace", "نسخ الرابط" },
    { "ctx_reload", "Sayfayı Yenile", "Reload Page", "Recargar Página", "إعادة تحميل الصفحة" },
    { "hint_select", "Seç", "Select", "Elegir", "تحديد" },
    { "hint_back", "Geri", "Back", "Atrás", "رجوع" },
    { "hint_search", "Ara/Klavye", "Search/OSK", "Buscar/Teclado", "بحث/لوحة مفاتيح" },
    { "hint_menu", "Menü", "Menu", "Menú", "قائمة" },
    { "hint_tabs", "Sekme", "Tabs", "Pestañas", "تبويبات" },
    { "hint_cursor", "İmleç", "Cursor", "Cursor", "المؤشر" },
    { "hint_scroll", "Kaydır", "Scroll", "Desplazar", "تمرير" },
    { "hint_fullscreen", "Tam Ekran", "Fullscreen", "Pantalla", "ملء الشاشة" },
    { "hint_settings", "Ayarlar", "Settings", "Ajustes", "الإعدادات" },
    { "home_subtitle", "Xbox 360 için modern, hızlı WPE WebKit 2.54.0 tarayıcı", "Fast, modern WPE WebKit 2.54.0 browser for Xbox 360", "Navegador WPE WebKit 2.54.0 moderno y rápido para Xbox 360", "متصفح WPE WebKit 2.54.0 حديث وسريع لجهاز Xbox 360" },
    { "home_search_hint", "Aramak veya site açmak için Y tuşuna bas ya da adres çubuğuna tıkla", "Press Y or click the address bar to search or open any URL", "Pulsa Y o haz clic en la barra para buscar o abrir una URL", "اضغط Y أو انقر على شريط العنوان للبحث أو فتح أي موقع" },
    { "home_ram_label", "Boş RAM", "Free RAM", "RAM Libre", "الذاكرة المتاحة" },
    { "home_mode_label", "Tek Aktif Sekme Modu", "Single Active Tab Mode", "Modo de 1 Pestaña Activa", "وضع التبويب النشط الواحد" },
    { "osk_url_title", "Arama veya Web Adresi", "Search or Web Address", "Buscar o Dirección Web", "بحث أو عنوان ويب" },
    { "osk_url_prompt", "Arama kelimesi veya URL yaz (ör. example.com)", "Type a search query or URL (e.g. example.com)", "Escribe una búsqueda o URL (ej. example.com)", "اكتب كلمة بحث أو رابط (مثال: example.com)" },
    { "osk_home_title", "Ana Sayfa Adresi", "Home Page URL", "Página de Inicio", "رابط الصفحة الرئيسية" },
    { "osk_home_prompt", "Ana sayfa URL'sini gir (veya about:home)", "Enter home page URL (or about:home)", "Introduce la URL de inicio (o about:home)", "أدخل رابط الصفحة الرئيسية (أو about:home)" },
    { "osk_input_title", "Metin Girişi", "Form Input", "Entrada de Texto", "إدخال النص" },
    { "osk_input_prompt", "Form alanına metin girin", "Enter text for the input field", "Escribe texto para el campo", "أدخل النص لحقل الإدخال" },
    { "unsafe_title", "Güvensiz Bağlantı", "Insecure Connection", "Conexión Insegura", "اتصال غير آمن" },
    { "unsafe_reason_http", "Şifrelenmemiş HTTP bağlantısı", "Unencrypted HTTP connection", "Conexión HTTP sin cifrar", "اتصال HTTP غير مشفر" },
    { "toast_copied", "Panoya kopyalandı", "Copied to clipboard", "Copiado al portapapeles", "تم النسخ إلى الحافظة" },
    { "toast_pasted", "Panodan yapıştırıldı", "Pasted from clipboard", "Pegado del portapapeles", "تم اللصق من الحافظة" },
    { "toast_link_copied", "Bağlantı panoya kopyalandı", "Link copied to clipboard", "Enlace copiado al portapapeles", "تم نسخ الرابط إلى الحافظة" },
    { "clip_clear", "Temizle", "Clear", "Borrar", "مسح" },
    { "clip_empty", "Pano boş. Kopyalanan metinler burada görünür.", "Clipboard is empty. Copied text appears here.", "Portapapeles vacío. El texto copiado aparece aquí.", "الحافظة فارغة. سيظهر النص المنسوخ هنا." },
    { "shields_title", "Vela Kalkanı (Shields)", "Vela Shields", "Escudos Vela", "دروع فيلا" },
    { "shields_blocked_fmt", "Bu sayfada engellenen: %u reklam & izleyici", "Blocked on this page: %u ads & trackers", "Bloqueado en esta página: %u anuncios", "تم الحظر في هذه الصفحة: %u إعلانات" },
    { "shields_site_level", "Engelleme Seviyesi (Bu Site):", "Blocking Level (This Site):", "Nivel de Bloqueo (Este Sitio):", "مستوى الحظر (هذا الموقع):" },
    { "shields_all_settings", "Tüm Kalkan & İzin Ayarları →", "All Shields & Permissions →", "Todos los Ajustes de Escudos →", "جميع إعدادات الدروع والأذونات →" },
    { "val_shields_off", "Kapalı", "Off", "Desact.", "إيقاف" },
    { "val_shields_std", "Standart", "Standard", "Estándar", "قياسي" },
    { "val_shields_agg", "Agresif", "Aggressive", "Agresivo", "صارم" },
    { "perm_cam", "Kamera (Kinect / USB)", "Camera (Kinect / USB)", "Cámara (Kinect / USB)", "الكاميرا (Kinect / USB)" },
    { "perm_mic", "Mikrofon (Kulaklık / Kinect)", "Microphone (Headset / Kinect)", "Micrófono (Auricular / Kinect)", "الميكروفون (سماعة / Kinect)" },
    { "perm_cammic", "Kamera ve Mikrofon", "Camera and Microphone", "Cámara y Micrófono", "الكاميرا والميكروفون" },
    { "perm_geo", "Konum (Geolocation)", "Location (Geolocation)", "Ubicación (Geolocalización)", "الموقع الجغرافي" },
    { "perm_wants_fmt", "%s erişimi istiyor.", "wants access to %s.", "solicita acceso a %s.", "يطلب الوصول إلى %s." },
    { "perm_saved_hint", "Kararınız Site İzinleri'ne kaydedilir.", "Your decision is saved in Site Permissions.", "Tu decisión se guarda en Permisos del Sitio.", "يتم حفظ قرارك في أذونات الموقع." },
    { "perm_allow", "İzin Ver", "Allow", "Permitir", "سماح" },
    { "perm_deny", "Engelle", "Block", "Bloquear", "حظر" },
    { "perm_this_site", "Bu site", "This site", "Este sitio", "هذا الموقع" },
    { "ram_used_fmt", "RAM: %u/512 MB", "RAM: %u/512 MB", "RAM: %u/512 MB", "RAM: %u/512 MB" },
    { "omnibox_search_fmt", "Ara: %s", "Search: %s", "Buscar: %s", "بحث: %s" },
    { "profile_default_name", "Varsayılan", "Default", "Predeterminado", "افتراضي" },
};

static char g_active_lang_code[16] = "en";

static void set_lang_kv(const char* key, const char* val)
{
    for (int i = 0; i < g_lang_count; ++i) {
        if (std::strcmp(g_lang_table[i].key, key) == 0) {
            snprintf(g_lang_table[i].val, sizeof(g_lang_table[i].val), "%s", val);
            return;
        }
    }
    if (g_lang_count < kMaxLangKeys) {
        snprintf(g_lang_table[g_lang_count].key, sizeof(g_lang_table[g_lang_count].key), "%s", key);
        snprintf(g_lang_table[g_lang_count].val, sizeof(g_lang_table[g_lang_count].val), "%s", val);
        ++g_lang_count;
    }
}

static void trim_crlf(char* s)
{
    size_t n = std::strlen(s);
    while (n > 0 && (s[n - 1] == '\r' || s[n - 1] == '\n' || s[n - 1] == ' ' || s[n - 1] == '\t'))
        s[--n] = 0;
}

static bool starts_with_ci(const char* s, const char* prefix)
{
    for (; *prefix; ++s, ++prefix) {
        if (!*s) return false;
        if (std::tolower((unsigned char)*s) != std::tolower((unsigned char)*prefix))
            return false;
    }
    return true;
}

static bool contains_ci(const char* hay, const char* needle)
{
    if (!needle || !*needle) return true;
    if (!hay || !*hay) return false;
    size_t nlen = std::strlen(needle);
    for (const char* p = hay; *p; ++p) {
        size_t i = 0;
        while (i < nlen && p[i] && std::tolower((unsigned char)p[i]) == std::tolower((unsigned char)needle[i]))
            ++i;
        if (i == nlen) return true;
    }
    return false;
}

static void url_encode(const char* src, char* dst, size_t cap)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t out = 0;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(src); *p && out + 4 < cap; ++p) {
        unsigned char c = *p;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            dst[out++] = static_cast<char>(c);
        } else if (c == ' ') {
            dst[out++] = '+';
        } else {
            dst[out++] = '%';
            dst[out++] = hex[(c >> 4) & 0xF];
            dst[out++] = hex[c & 0xF];
        }
    }
    dst[out] = 0;
}

static void enforce_single_active_tab(XcBrowserState* st)
{
    for (int i = 0; i < st->tab_count; ++i)
        st->tabs[i].suspended = (i == st->active_tab) ? 0 : 1;
}

static void init_default_settings(XcBrowserSettings* s, const char* profile_id)
{
    std::memset(s, 0, sizeof(*s));
    snprintf(s->lang_code, sizeof(s->lang_code), "en");
    s->search_engine = XC_SEARCH_GOOGLE;
    s->javascript_enabled = 1;
    s->fullscreen = 0;
    s->mobile_ua = 0;
    snprintf(s->home_url, sizeof(s->home_url), "about:home");
    s->theme_light = 0;
    s->accent_index = XC_ACCENT_CYAN;
    s->bar_position = 0;
    s->zoom_pct = 100;
    s->ui_scale_pct = 100;
    s->wallpaper_index = XC_WALLPAPER_NEBULA;
    s->cursor_style = XC_CURSOR_VELA_MODERN;
    s->cursor_size = 1;
    s->cursor_color = 0;
    s->third_party_cookies = XC_3P_COOKIES_BLOCK;
    s->warn_insecure_http = 1;
    s->show_toolbar_ram = 1;
    snprintf(s->active_profile_id, sizeof(s->active_profile_id), "%s",
             (profile_id && *profile_id) ? profile_id : "default");
    s->download_dir_mode = 0; /* game:\Downloads */
    s->shields_level = 1;     /* Standard (safe default) */
    s->shields_cosmetic = 1;
    s->shields_scriptlets = 1;
    s->shields_annoyances = 1;
    s->shields_strip_utm = 1;
    s->shields_https_upgrade = 1;
    s->shields_fingerprint = 1;
    s->show_bookmarks_bar = 1;
    s->show_home_shortcuts = 1;
    snprintf(s->custom_wallpaper_path, sizeof(s->custom_wallpaper_path), "game:\\wallpaper.png");
    s->dpi_bypass = 0;
    snprintf(s->doh_url, sizeof(s->doh_url), "https://1.1.1.1/dns-query");
    s->proxy_url[0] = 0;
    s->userscripts_enabled = 1;
    s->wireguard_enabled = 0;
    s->gpu_video_accel = 1;
}

static void probe_available_langs(XcBrowserState* st, const char* lang_dir)
{
    static const char* candidates[] = { "en", "tr", "es", "de", "fr", "it", "pt", "ru", "ja", "ar" };
    st->available_lang_count = 0;
    for (size_t i = 0; i < sizeof(candidates) / sizeof(candidates[0]) && st->available_lang_count < XC_MAX_LANGS; ++i) {
        char path[256];
        snprintf(path, sizeof(path), "%s\\%s.lang", lang_dir ? lang_dir : "game:\\lang", candidates[i]);
        FILE* f = std::fopen(path, "rb");
        if (f) {
            char display[48];
            snprintf(display, sizeof(display), "%s", candidates[i]);
            char line[256];
            while (std::fgets(line, sizeof(line), f)) {
                trim_crlf(line);
                if (std::strncmp(line, "lang_name=", 10) == 0 && line[10]) {
                    snprintf(display, sizeof(display), "%s", line + 10);
                    break;
                }
            }
            std::fclose(f);
            snprintf(st->available_langs[st->available_lang_count].code, 16, "%s", candidates[i]);
            snprintf(st->available_langs[st->available_lang_count].display_name, 48, "%s", display);
            ++st->available_lang_count;
        }
    }
    if (st->available_lang_count == 0) {
        snprintf(st->available_langs[0].code, 16, "en");
        snprintf(st->available_langs[0].display_name, 48, "English");
        snprintf(st->available_langs[1].code, 16, "tr");
        snprintf(st->available_langs[1].display_name, 48, "Türkçe");
        snprintf(st->available_langs[2].code, 16, "es");
        snprintf(st->available_langs[2].display_name, 48, "Español");
        st->available_lang_count = 3;
    }
}

static void sanitize_id(const char* name, char* out_id, size_t cap)
{
    size_t n = 0;
    for (const char* p = name; p && *p && n + 1 < cap; ++p) {
        unsigned char c = (unsigned char)*p;
        if (std::isalnum(c)) out_id[n++] = (char)std::tolower(c);
        else if (c == ' ' || c == '-' || c == '_') out_id[n++] = '_';
    }
    if (n == 0) snprintf(out_id, cap, "user");
    else out_id[n] = 0;
}

static void save_profiles_list(const XcBrowserState* st)
{
    FILE* f = std::fopen("game:\\vela-profiles.ini", "wb");
    if (!f) return;
    std::fprintf(f, "active=%s\n", st->settings.active_profile_id);
    for (int i = 0; i < st->profile_count; ++i)
        std::fprintf(f, "profile=%s|%s|%d\n", st->profiles[i].id, st->profiles[i].name, st->profiles[i].color_index);
    std::fclose(f);
}

static void load_profiles_list(XcBrowserState* st)
{
    st->profile_count = 0;
    st->active_profile_index = 0;
    FILE* f = std::fopen("game:\\vela-profiles.ini", "rb");
    char active_id[32] = "default";
    if (f) {
        char line[256];
        while (std::fgets(line, sizeof(line), f)) {
            trim_crlf(line);
            if (std::strncmp(line, "active=", 7) == 0 && line[7]) {
                snprintf(active_id, sizeof(active_id), "%s", line + 7);
            } else if (std::strncmp(line, "profile=", 8) == 0 && st->profile_count < XC_MAX_PROFILES) {
                char* p1 = line + 8;
                char* p2 = std::strchr(p1, '|');
                if (!p2) continue;
                *p2++ = 0;
                char* p3 = std::strchr(p2, '|');
                int col = 0;
                if (p3) { *p3++ = 0; col = std::atoi(p3); }
                XcProfileInfo* pr = &st->profiles[st->profile_count++];
                snprintf(pr->id, sizeof(pr->id), "%s", p1);
                snprintf(pr->name, sizeof(pr->name), "%s", p2);
                pr->color_index = (col >= 0 && col < XC_ACCENT_COUNT) ? col : 0;
            }
        }
        std::fclose(f);
    }
    if (st->profile_count == 0) {
        snprintf(st->profiles[0].id, sizeof(st->profiles[0].id), "default");
        snprintf(st->profiles[0].name, sizeof(st->profiles[0].name), "Varsayilan");
        st->profiles[0].color_index = XC_ACCENT_CYAN;
        st->profile_count = 1;
    }
    st->active_profile_index = 0;
    for (int i = 0; i < st->profile_count; ++i) {
        if (std::strcmp(st->profiles[i].id, active_id) == 0) {
            st->active_profile_index = i;
            break;
        }
    }
    snprintf(st->settings.active_profile_id, sizeof(st->settings.active_profile_id), "%s",
             st->profiles[st->active_profile_index].id);
}

static void history_save(const XcBrowserState* st)
{
    char path[256];
    xc_profile_file_path(st, "history.ini", path, sizeof(path));
    FILE* f = std::fopen(path, "wb");
    if (!f) return;
    for (int i = 0; i < st->global_history_count; ++i) {
        const XcHistoryEntry* e = &st->global_history[i];
        std::fprintf(f, "%u|%u|%s|%s\n", e->visit_count, e->last_visit_sec, e->url, e->title);
    }
    std::fclose(f);
}

static void history_load(XcBrowserState* st)
{
    st->global_history_count = 0;
    char path[256];
    xc_profile_file_path(st, "history.ini", path, sizeof(path));
    FILE* f = std::fopen(path, "rb");
    if (!f) return;
    char line[768];
    while (std::fgets(line, sizeof(line), f) && st->global_history_count < XC_MAX_GLOBAL_HISTORY) {
        trim_crlf(line);
        char* p1 = std::strchr(line, '|'); if (!p1) continue; *p1++ = 0;
        char* p2 = std::strchr(p1, '|');   if (!p2) continue; *p2++ = 0;
        char* p3 = std::strchr(p2, '|');   if (!p3) continue; *p3++ = 0;
        XcHistoryEntry* e = &st->global_history[st->global_history_count++];
        e->visit_count = (unsigned)std::strtoul(line, nullptr, 10);
        e->last_visit_sec = (unsigned)std::strtoul(p1, nullptr, 10);
        snprintf(e->url, sizeof(e->url), "%s", p2);
        snprintf(e->title, sizeof(e->title), "%s", p3);
    }
    std::fclose(f);
}

static void perms_save(const XcBrowserState* st)
{
    char path[256];
    xc_profile_file_path(st, "perms.ini", path, sizeof(path));
    FILE* f = std::fopen(path, "wb");
    if (!f) return;
    for (int i = 0; i < st->site_perm_count; ++i) {
        const XcSitePerm* p = &st->site_perms[i];
        std::fprintf(f, "%s|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d\n",
            p->host, p->js_allow, p->cookies_allow, p->third_party_allow,
            p->clipboard_allow, p->popups_allow, p->media_allow,
            p->camera_allow, p->mic_allow, p->geo_allow, p->shields_override);
    }
    std::fclose(f);
}

static void perms_load(XcBrowserState* st)
{
    st->site_perm_count = 0;
    char path[256];
    xc_profile_file_path(st, "perms.ini", path, sizeof(path));
    FILE* f = std::fopen(path, "rb");
    if (!f) return;
    char line[320];
    while (std::fgets(line, sizeof(line), f) && st->site_perm_count < XC_MAX_SITE_PERMS) {
        trim_crlf(line);
        char host[128] = {0};
        int a = -1, b = -1, c = -1, d = -1, e = -1, g = -1;
        int cam = -1, mic = -1, geo = -1, sh = -1;
        char* sep = std::strchr(line, '|');
        if (!sep) continue;
        *sep = 0;
        snprintf(host, sizeof(host), "%s", line);
        int n = std::sscanf(sep + 1, "%d|%d|%d|%d|%d|%d|%d|%d|%d|%d", &a, &b, &c, &d, &e, &g, &cam, &mic, &geo, &sh);
        if (n >= 6) {
            XcSitePerm* p = &st->site_perms[st->site_perm_count++];
            snprintf(p->host, sizeof(p->host), "%s", host);
            p->js_allow = a; p->cookies_allow = b; p->third_party_allow = c;
            p->clipboard_allow = d; p->popups_allow = e; p->media_allow = g;
            p->camera_allow = (n >= 7) ? cam : -1;
            p->mic_allow = (n >= 8) ? mic : -1;
            p->geo_allow = (n >= 9) ? geo : -1;
            p->shields_override = (n >= 10) ? sh : -1;
        }
    }
    std::fclose(f);
}

/* Lightweight deterministic stream obfuscation for autofill vault at rest */
static void autofill_xor_crypt(unsigned char* data, size_t len, const char* profile_id)
{
    uint32_t state = 0x56454C41u; /* 'VELA' */
    for (const char* p = profile_id; p && *p; ++p)
        state = state * 16777619u ^ (unsigned char)*p;
    for (size_t i = 0; i < len; ++i) {
        state = state * 1664525u + 1013904223u;
        data[i] ^= (unsigned char)((state >> 16) & 0xFFu);
    }
}

static void autofill_save(const XcBrowserState* st)
{
    char path[256];
    xc_profile_file_path(st, "autofill.dat", path, sizeof(path));
    FILE* f = std::fopen(path, "wb");
    if (!f) return;
    char buf[512];
    for (int i = 0; i < st->autofill_count; ++i) {
        const XcAutofillEntry* a = &st->autofill[i];
        int n = snprintf(buf, sizeof(buf), "%d|%s|%s|%s|%s|%s\n",
            a->kind, a->domain, a->label, a->field1, a->field2, a->field3);
        if (n > 0) {
            unsigned char enc[512];
            size_t ulen = (size_t)n < sizeof(enc) ? (size_t)n : sizeof(enc) - 1;
            std::memcpy(enc, buf, ulen);
            autofill_xor_crypt(enc, ulen, st->settings.active_profile_id);
            uint16_t hdr = (uint16_t)ulen;
            std::fwrite(&hdr, 2, 1, f);
            std::fwrite(enc, 1, ulen, f);
        }
    }
    std::fclose(f);
}

static void autofill_load(XcBrowserState* st)
{
    st->autofill_count = 0;
    char path[256];
    xc_profile_file_path(st, "autofill.dat", path, sizeof(path));
    FILE* f = std::fopen(path, "rb");
    if (!f) return;
    uint16_t hdr = 0;
    while (std::fread(&hdr, 2, 1, f) == 1 && st->autofill_count < XC_MAX_AUTOFILL) {
        if (hdr == 0 || hdr >= 512) break;
        unsigned char enc[512];
        if (std::fread(enc, 1, hdr, f) != hdr) break;
        autofill_xor_crypt(enc, hdr, st->settings.active_profile_id);
        enc[hdr] = 0;
        char* line = reinterpret_cast<char*>(enc);
        trim_crlf(line);
        char* parts[6] = { line, nullptr, nullptr, nullptr, nullptr, nullptr };
        int pc = 1;
        for (char* p = line; *p && pc < 6; ++p) {
            if (*p == '|') { *p = 0; parts[pc++] = p + 1; }
        }
        if (pc == 6) {
            XcAutofillEntry* a = &st->autofill[st->autofill_count++];
            a->kind = std::atoi(parts[0]);
            snprintf(a->domain, sizeof(a->domain), "%s", parts[1]);
            snprintf(a->label, sizeof(a->label), "%s", parts[2]);
            snprintf(a->field1, sizeof(a->field1), "%s", parts[3]);
            snprintf(a->field2, sizeof(a->field2), "%s", parts[4]);
            snprintf(a->field3, sizeof(a->field3), "%s", parts[5]);
        }
    }
    std::fclose(f);
}

static void bookmarks_save(const XcBrowserState* st)
{
    char path[256];
    xc_profile_file_path(st, "bookmarks.ini", path, sizeof(path));
    FILE* f = std::fopen(path, "wb");
    if (!f) return;
    for (int i = 0; i < st->bookmark_count; ++i)
        std::fprintf(f, "%s|%s\n", st->bookmarks[i].url, st->bookmarks[i].title);
    std::fclose(f);
}

static void bookmarks_load(XcBrowserState* st)
{
    st->bookmark_count = 0;
    char path[256];
    xc_profile_file_path(st, "bookmarks.ini", path, sizeof(path));
    FILE* f = std::fopen(path, "rb");
    if (!f) return;
    char line[768];
    while (std::fgets(line, sizeof(line), f) && st->bookmark_count < XC_MAX_BOOKMARKS) {
        trim_crlf(line);
        char* sep = std::strchr(line, '|');
        if (!sep || sep == line) continue;
        *sep = 0;
        XcBookmarkEntry* b = &st->bookmarks[st->bookmark_count++];
        snprintf(b->url, sizeof(b->url), "%s", line);
        snprintf(b->title, sizeof(b->title), "%s", sep[1] ? (sep + 1) : line);
    }
    std::fclose(f);
}

static void dismissed_shortcuts_save(const XcBrowserState* st)
{
    char path[256];
    xc_profile_file_path(st, "shortcuts-hidden.ini", path, sizeof(path));
    FILE* f = std::fopen(path, "wb");
    if (!f) return;
    for (int i = 0; i < st->dismissed_shortcut_count; ++i)
        std::fprintf(f, "%s\n", st->dismissed_shortcuts[i]);
    std::fclose(f);
}

static void dismissed_shortcuts_load(XcBrowserState* st)
{
    st->dismissed_shortcut_count = 0;
    char path[256];
    xc_profile_file_path(st, "shortcuts-hidden.ini", path, sizeof(path));
    FILE* f = std::fopen(path, "rb");
    if (!f) return;
    char line[256];
    while (std::fgets(line, sizeof(line), f) && st->dismissed_shortcut_count < XC_MAX_DISMISSED_SHORTCUTS) {
        trim_crlf(line);
        if (!line[0]) continue;
        snprintf(st->dismissed_shortcuts[st->dismissed_shortcut_count++], 128, "%s", line);
    }
    std::fclose(f);
}

static void load_active_profile_data(XcBrowserState* st, const char* lang_dir)
{
    char pid[32];
    snprintf(pid, sizeof(pid), "%s", st->settings.active_profile_id);
    init_default_settings(&st->settings, pid);

    char spath[256];
    xc_profile_file_path(st, "settings.ini", spath, sizeof(spath));
    if (!xc_settings_load(&st->settings, spath) && std::strcmp(pid, "default") == 0)
        xc_settings_load(&st->settings, "game:\\vela-settings.ini");
    snprintf(st->settings.active_profile_id, sizeof(st->settings.active_profile_id), "%s", pid);

    xc_lang_load(lang_dir, st->settings.lang_code);
    history_load(st);
    perms_load(st);
    autofill_load(st);
    bookmarks_load(st);
    dismissed_shortcuts_load(st);
}

} // namespace

extern "C" void xc_extract_host(const char* url, char* out_host, size_t out_cap)
{
    if (!out_host || out_cap == 0) return;
    out_host[0] = 0;
    if (!url || !*url) return;
    const char* p = std::strstr(url, "://");
    p = p ? (p + 3) : url;
    size_t n = 0;
    while (*p && *p != '/' && *p != ':' && *p != '?' && *p != '#' && n + 1 < out_cap)
        out_host[n++] = (char)std::tolower((unsigned char)*p++);
    out_host[n] = 0;
}

extern "C" void xc_profile_file_path(const XcBrowserState* st, const char* filename, char* out_path, size_t out_cap)
{
    const char* pid = (st && st->settings.active_profile_id[0]) ? st->settings.active_profile_id : "default";
    if (std::strcmp(pid, "default") == 0)
        snprintf(out_path, out_cap, "game:\\vela-%s", filename ? filename : "data");
    else
        snprintf(out_path, out_cap, "game:\\vela-p-%s-%s", pid, filename ? filename : "data");
}

extern "C" void xc_https_set_accept_language(const char* lang_code);

extern "C" int xc_lang_load(const char* lang_dir, const char* code)
{
    g_lang_count = 0;
    const char* use_code = (code && *code) ? code : "en";
    snprintf(g_active_lang_code, sizeof(g_active_lang_code), "%s", use_code);
    xc_https_set_accept_language(use_code);

    bool is_en = (std::strcmp(use_code, "en") == 0);
    bool is_es = (std::strcmp(use_code, "es") == 0);
    bool is_ar = (std::strcmp(use_code, "ar") == 0);
    for (size_t i = 0; i < sizeof(kDefaults) / sizeof(kDefaults[0]); ++i) {
        const char* v = is_ar ? kDefaults[i].ar : (is_es ? kDefaults[i].es : (is_en ? kDefaults[i].en : kDefaults[i].tr));
        set_lang_kv(kDefaults[i].key, v);
    }

    char path[256];
    snprintf(path, sizeof(path), "%s\\%s.lang", lang_dir ? lang_dir : "game:\\lang", use_code);
    FILE* f = std::fopen(path, "rb");
    if (!f)
        return 0;

    char line[320];
    while (std::fgets(line, sizeof(line), f)) {
        char* p = line;
        if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF)
            p += 3;
        trim_crlf(p);
        if (!*p || *p == '#')
            continue;
        char* eq = std::strchr(p, '=');
        if (!eq || eq == p)
            continue;
        *eq = 0;
        set_lang_kv(p, eq + 1);
    }
    std::fclose(f);
    return 1;
}

extern "C" const char* xc_lang_get(const char* key)
{
    if (!key)
        return "";
    for (int i = 0; i < g_lang_count; ++i) {
        if (std::strcmp(g_lang_table[i].key, key) == 0)
            return g_lang_table[i].val;
    }
    return key;
}

extern "C" void xc_lang_cycle(XcBrowserState* st, const char* lang_dir)
{
    if (!st || st->available_lang_count <= 1)
        return;
    int cur = 0;
    for (int i = 0; i < st->available_lang_count; ++i) {
        if (std::strcmp(st->available_langs[i].code, st->settings.lang_code) == 0) {
            cur = i;
            break;
        }
    }
    int next = (cur + 1) % st->available_lang_count;
    snprintf(st->settings.lang_code, sizeof(st->settings.lang_code), "%s", st->available_langs[next].code);
    xc_lang_load(lang_dir, st->settings.lang_code);
}

extern "C" void xc_omnibox_resolve(const char* input, int search_engine, char* out_url, size_t out_cap)
{
    if (!out_url || out_cap == 0)
        return;
    out_url[0] = 0;
    if (!input) {
        snprintf(out_url, out_cap, "about:home");
        return;
    }
    while (*input == ' ' || *input == '\t') ++input;
    if (!*input) {
        snprintf(out_url, out_cap, "about:home");
        return;
    }
    if (starts_with_ci(input, "https://") || starts_with_ci(input, "http://") ||
        starts_with_ci(input, "about:") || starts_with_ci(input, "vela://")) {
        snprintf(out_url, out_cap, "%s", input);
        return;
    }
    bool has_space = std::strchr(input, ' ') != nullptr;
    const char* dot = std::strchr(input, '.');
    if (!has_space && dot && dot != input && dot[1] != 0) {
        snprintf(out_url, out_cap, "https://%s", input);
        return;
    }
    char encoded[384];
    url_encode(input, encoded, sizeof(encoded));
    if (search_engine == XC_SEARCH_DUCKDUCKGO)
        snprintf(out_url, out_cap, "https://html.duckduckgo.com/html/?q=%s", encoded);
    else if (search_engine == XC_SEARCH_WIKIPEDIA)
        snprintf(out_url, out_cap, "https://en.wikipedia.org/wiki/Special:Search?search=%s", encoded);
    else if (search_engine == XC_SEARCH_BRAVE)
        snprintf(out_url, out_cap, "https://search.brave.com/search?q=%s", encoded);
    else
        snprintf(out_url, out_cap, "https://www.google.com/search?q=%s", encoded);
}

extern "C" void xc_omnibox_update_suggestions(XcBrowserState* st, const char* query)
{
    if (!st) return;
    st->suggestion_count = 0;
    st->omnibox_focus = 0;
    snprintf(st->omnibox_query, sizeof(st->omnibox_query), "%s", query ? query : "");

    auto add_sugg = [&](const char* url, const char* title, int is_search) {
        if (st->suggestion_count >= XC_MAX_SUGGESTIONS) return;
        for (int i = 0; i < st->suggestion_count; ++i) {
            if (std::strcmp(st->suggestions[i].url, url) == 0) return;
        }
        XcOmniboxSuggestion* s = &st->suggestions[st->suggestion_count++];
        snprintf(s->url, sizeof(s->url), "%s", url);
        snprintf(s->title, sizeof(s->title), "%s", title && *title ? title : url);
        s->is_search = is_search;
    };

    // 0) Top action row: Open Xbox OSK keyboard
    add_sugg("vela-action://open-osk", xc_lang_get("url_placeholder"), 2);

    // 1) Matching history entries (most recent / frequent first)
    for (int i = st->global_history_count - 1; i >= 0 && st->suggestion_count < XC_MAX_SUGGESTIONS; --i) {
        const XcHistoryEntry* h = &st->global_history[i];
        if (!query || !*query || contains_ci(h->url, query) || contains_ci(h->title, query))
            add_sugg(h->url, h->title, 0);
    }

    // 2) Built-in quick suggestions
    struct BuiltinSugg { const char* url; const char* title; };
    const BuiltinSugg kBuiltins[] = {
        { "https://www.google.com/", "Google" },
        { "https://www.youtube.com/", "YouTube" },
        { "https://github.com/", "GitHub" },
        { "https://en.wikipedia.org/", "Wikipedia" },
        { "https://www.reddit.com/", "Reddit" },
        { "vela://settings", xc_lang_get("btn_settings") },
        { "vela://history", xc_lang_get("btn_history") },
    };
    for (size_t i = 0; i < sizeof(kBuiltins) / sizeof(kBuiltins[0]) && st->suggestion_count < XC_MAX_SUGGESTIONS; ++i) {
        if (!query || !*query || contains_ci(kBuiltins[i].url, query) || contains_ci(kBuiltins[i].title, query))
            add_sugg(kBuiltins[i].url, kBuiltins[i].title, 0);
    }

    // 3) Direct search suggestion if query is non-empty
    if (query && *query && st->suggestion_count < XC_MAX_SUGGESTIONS) {
        char resolved[XC_URL_MAX];
        xc_omnibox_resolve(query, st->settings.search_engine, resolved, sizeof(resolved));
        char label[XC_TITLE_MAX];
        snprintf(label, sizeof(label), xc_lang_get("omnibox_search_fmt"), query);
        add_sugg(resolved, label, 1);
    }
}

extern "C" void xc_browser_state_init(XcBrowserState* st, const char* lang_dir, const char* settings_path)
{
    std::memset(st, 0, sizeof(*st));
    init_default_settings(&st->settings, "default");
    probe_available_langs(st, lang_dir);
    load_profiles_list(st);
    load_active_profile_data(st, lang_dir);
    if (settings_path && std::strcmp(st->settings.active_profile_id, "default") == 0) {
        xc_settings_load(&st->settings, settings_path);
        xc_lang_load(lang_dir, st->settings.lang_code);
    }

    st->cursor_x = 640.0f;
    st->cursor_y = 360.0f;
    st->toolbar_focus = -1;
    st->settings_open = 0;
    st->settings_focus = 0;
    st->settings_section = 0;
    st->active_download_pct = -1;

    xc_tab_new(st, st->settings.home_url, xc_lang_get("tab_home"));
}

extern "C" int xc_tab_new(XcBrowserState* st, const char* url, const char* title)
{
    if (!st || st->tab_count >= XC_MAX_TABS)
        return -1;
    int idx = st->tab_count++;
    XcTabEntry* t = &st->tabs[idx];
    std::memset(t, 0, sizeof(*t));
    const char* u = (url && *url) ? url : "about:home";
    snprintf(t->url, sizeof(t->url), "%s", u);
    snprintf(t->title, sizeof(t->title), "%s", (title && *title) ? title : u);
    snprintf(t->history[0], sizeof(t->history[0]), "%s", u);
    t->history_count = 1;
    t->history_index = 0;
    t->scroll_y = 0;
    st->active_tab = idx;
    enforce_single_active_tab(st);
    return idx;
}

extern "C" int xc_tab_new_incognito(XcBrowserState* st, const char* url, const char* title)
{
    int idx = xc_tab_new(st, url, title);
    if (idx >= 0)
        st->tabs[idx].incognito = 1;
    return idx;
}

extern "C" int xc_tab_is_incognito(const XcBrowserState* st)
{
    if (!st || st->tab_count <= 0 || st->active_tab < 0 || st->active_tab >= st->tab_count)
        return 0;
    return st->tabs[st->active_tab].incognito ? 1 : 0;
}

extern "C" int xc_tab_switch(XcBrowserState* st, int index)
{
    if (!st || index < 0 || index >= st->tab_count)
        return 0;
    st->active_tab = index;
    enforce_single_active_tab(st);
    return 1;
}

extern "C" int xc_tab_close(XcBrowserState* st, int index)
{
    if (!st || index < 0 || index >= st->tab_count)
        return 0;
    if (st->tab_count == 1) {
        st->tab_count = 0;
        xc_tab_new(st, st->settings.home_url, xc_lang_get("tab_home"));
        return 1;
    }
    for (int i = index; i + 1 < st->tab_count; ++i)
        st->tabs[i] = st->tabs[i + 1];
    --st->tab_count;
    if (index < st->active_tab)
        --st->active_tab;
    if (st->active_tab >= st->tab_count)
        st->active_tab = st->tab_count - 1;
    enforce_single_active_tab(st);
    return 1;
}

extern "C" void xc_tab_close_all_to_home(XcBrowserState* st)
{
    if (!st) return;
    st->tab_count = 0;
    st->active_tab = 0;
    st->omnibox_open = 0;
    st->clipboard_open = 0;
    st->context_open = 0;
    st->settings_open = 0;
    xc_tab_new(st, "about:home", xc_lang_get("tab_home"));
}

extern "C" void xc_tab_navigate(XcBrowserState* st, const char* raw_input_or_url)
{
    if (!st || st->tab_count == 0)
        return;
    char resolved[XC_URL_MAX];
    xc_omnibox_resolve(raw_input_or_url, st->settings.search_engine, resolved, sizeof(resolved));
    XcTabEntry* t = &st->tabs[st->active_tab];
    snprintf(t->url, sizeof(t->url), "%s", resolved);
    if (t->history_index + 1 < XC_MAX_HISTORY) {
        t->history_index++;
        t->history_count = t->history_index + 1;
    } else {
        for (int i = 0; i + 1 < XC_MAX_HISTORY; ++i)
            std::memcpy(t->history[i], t->history[i + 1], XC_URL_MAX);
        t->history_index = XC_MAX_HISTORY - 1;
        t->history_count = XC_MAX_HISTORY;
    }
    snprintf(t->history[t->history_index], XC_URL_MAX, "%s", resolved);
    t->scroll_y = 0;
    if (std::strcmp(resolved, "about:home") == 0)
        snprintf(t->title, sizeof(t->title), "%s", xc_lang_get("tab_home"));
    else if (std::strcmp(resolved, "vela://settings") == 0)
        snprintf(t->title, sizeof(t->title), "%s", xc_lang_get("settings_title"));
    else if (std::strcmp(resolved, "vela://history") == 0)
        snprintf(t->title, sizeof(t->title), "%s", xc_lang_get("btn_history"));
    else if (std::strcmp(resolved, "vela://downloads") == 0)
        snprintf(t->title, sizeof(t->title), "%s", xc_lang_get("btn_downloads"));
    else
        snprintf(t->title, sizeof(t->title), "%s", resolved);
}

extern "C" int xc_tab_can_back(const XcBrowserState* st)
{
    return st && st->tab_count > 0 && st->tabs[st->active_tab].history_index > 0;
}

extern "C" int xc_tab_can_forward(const XcBrowserState* st)
{
    if (!st || st->tab_count == 0) return 0;
    const XcTabEntry* t = &st->tabs[st->active_tab];
    return t->history_index + 1 < t->history_count;
}

extern "C" int xc_tab_go_back(XcBrowserState* st)
{
    if (!xc_tab_can_back(st)) return 0;
    XcTabEntry* t = &st->tabs[st->active_tab];
    --t->history_index;
    snprintf(t->url, sizeof(t->url), "%s", t->history[t->history_index]);
    t->scroll_y = 0;
    return 1;
}

extern "C" int xc_tab_go_forward(XcBrowserState* st)
{
    if (!xc_tab_can_forward(st)) return 0;
    XcTabEntry* t = &st->tabs[st->active_tab];
    ++t->history_index;
    snprintf(t->url, sizeof(t->url), "%s", t->history[t->history_index]);
    t->scroll_y = 0;
    return 1;
}

extern "C" void xc_tab_set_title(XcBrowserState* st, const char* title)
{
    if (!st || st->tab_count == 0 || !title || !*title)
        return;
    snprintf(st->tabs[st->active_tab].title, XC_TITLE_MAX, "%s", title);
}

extern "C" int xc_settings_save(const XcBrowserSettings* s, const char* path)
{
    if (!s || !path) return 0;
    FILE* f = std::fopen(path, "wb");
    if (!f) return 0;
    std::fprintf(f,
        "lang=%s\nsearch_engine=%d\njavascript=%d\nfullscreen=%d\nmobile_ua=%d\nhome_url=%s\n"
        "theme_light=%d\naccent_index=%d\nbar_position=%d\nzoom_pct=%d\nui_scale_pct=%d\n"
        "wallpaper_index=%d\ncursor_style=%d\ncursor_size=%d\ncursor_color=%d\n"
        "third_party_cookies=%d\nwarn_insecure_http=%d\nshow_toolbar_ram=%d\nactive_profile=%s\n"
        "download_dir_mode=%d\nshields_level=%d\nshields_cosmetic=%d\nshields_scriptlets=%d\n"
        "shields_annoyances=%d\nshields_strip_utm=%d\nshields_https_upgrade=%d\nshields_fingerprint=%d\n"
        "show_bookmarks_bar=%d\nshow_home_shortcuts=%d\ncustom_wallpaper_path=%s\n"
        "dpi_bypass=%d\ndoh_url=%s\nproxy_url=%s\n"
        "userscripts_enabled=%d\nwireguard_enabled=%d\ngpu_video_accel=%d\n",
        s->lang_code, s->search_engine, s->javascript_enabled, s->fullscreen, s->mobile_ua, s->home_url,
        s->theme_light, s->accent_index, s->bar_position, s->zoom_pct, s->ui_scale_pct,
        s->wallpaper_index, s->cursor_style, s->cursor_size, s->cursor_color,
        s->third_party_cookies, s->warn_insecure_http, s->show_toolbar_ram, s->active_profile_id,
        s->download_dir_mode, s->shields_level, s->shields_cosmetic, s->shields_scriptlets,
        s->shields_annoyances, s->shields_strip_utm, s->shields_https_upgrade, s->shields_fingerprint,
        s->show_bookmarks_bar, s->show_home_shortcuts, s->custom_wallpaper_path,
        s->dpi_bypass, s->doh_url, s->proxy_url,
        s->userscripts_enabled, s->wireguard_enabled, s->gpu_video_accel);
    std::fclose(f);
    return 1;
}

extern "C" int xc_settings_load(XcBrowserSettings* s, const char* path)
{
    if (!s || !path) return 0;
    FILE* f = std::fopen(path, "rb");
    if (!f) return 0;
    char line[600];
    while (std::fgets(line, sizeof(line), f)) {
        trim_crlf(line);
        if (std::strncmp(line, "lang=", 5) == 0 && line[5])
            snprintf(s->lang_code, sizeof(s->lang_code), "%s", line + 5);
        else if (std::strncmp(line, "search_engine=", 14) == 0) {
            int v = std::atoi(line + 14);
            s->search_engine = (v >= 0 && v < XC_SEARCH_COUNT) ? v : 0;
        }
        else if (std::strncmp(line, "javascript=", 11) == 0)
            s->javascript_enabled = std::atoi(line + 11) ? 1 : 0;
        else if (std::strncmp(line, "fullscreen=", 11) == 0)
            s->fullscreen = std::atoi(line + 11) ? 1 : 0;
        else if (std::strncmp(line, "mobile_ua=", 10) == 0)
            s->mobile_ua = std::atoi(line + 10) ? 1 : 0;
        else if (std::strncmp(line, "home_url=", 9) == 0 && line[9])
            snprintf(s->home_url, sizeof(s->home_url), "%s", line + 9);
        else if (std::strncmp(line, "theme_light=", 12) == 0)
            s->theme_light = std::atoi(line + 12) ? 1 : 0;
        else if (std::strncmp(line, "accent_index=", 13) == 0) {
            int v = std::atoi(line + 13);
            s->accent_index = (v >= 0 && v < XC_ACCENT_COUNT) ? v : 0;
        } else if (std::strncmp(line, "bar_position=", 13) == 0)
            s->bar_position = std::atoi(line + 13) ? 1 : 0;
        else if (std::strncmp(line, "zoom_pct=", 9) == 0) {
            int v = std::atoi(line + 9);
            if (v >= 75 && v <= 200) s->zoom_pct = v;
        } else if (std::strncmp(line, "ui_scale_pct=", 13) == 0) {
            int v = std::atoi(line + 13);
            if (v >= 85 && v <= 135) s->ui_scale_pct = v;
        } else if (std::strncmp(line, "wallpaper_index=", 16) == 0) {
            int v = std::atoi(line + 16);
            s->wallpaper_index = (v >= 0 && v < XC_WALLPAPER_COUNT) ? v : 0;
        } else if (std::strncmp(line, "cursor_style=", 13) == 0) {
            int v = std::atoi(line + 13);
            s->cursor_style = (v >= 0 && v < XC_CURSOR_COUNT) ? v : 0;
        } else if (std::strncmp(line, "cursor_size=", 12) == 0) {
            int v = std::atoi(line + 12);
            s->cursor_size = (v >= 0 && v <= 2) ? v : 1;
        } else if (std::strncmp(line, "cursor_color=", 13) == 0) {
            int v = std::atoi(line + 13);
            s->cursor_color = (v >= 0 && v <= 3) ? v : 0;
        } else if (std::strncmp(line, "third_party_cookies=", 20) == 0) {
            int v = std::atoi(line + 20);
            s->third_party_cookies = (v >= 0 && v <= 2) ? v : 1;
        } else if (std::strncmp(line, "warn_insecure_http=", 19) == 0)
            s->warn_insecure_http = std::atoi(line + 19) ? 1 : 0;
        else if (std::strncmp(line, "show_toolbar_ram=", 17) == 0)
            s->show_toolbar_ram = std::atoi(line + 17) ? 1 : 0;
        else if (std::strncmp(line, "download_dir_mode=", 18) == 0) {
            int v = std::atoi(line + 18); s->download_dir_mode = (v >= 0 && v <= 2) ? v : 0;
        } else if (std::strncmp(line, "shields_level=", 14) == 0) {
            int v = std::atoi(line + 14); s->shields_level = (v >= 0 && v <= 2) ? v : 1;
        } else if (std::strncmp(line, "shields_cosmetic=", 17) == 0)
            s->shields_cosmetic = std::atoi(line + 17) ? 1 : 0;
        else if (std::strncmp(line, "shields_scriptlets=", 19) == 0)
            s->shields_scriptlets = std::atoi(line + 19) ? 1 : 0;
        else if (std::strncmp(line, "shields_annoyances=", 19) == 0)
            s->shields_annoyances = std::atoi(line + 19) ? 1 : 0;
        else if (std::strncmp(line, "shields_strip_utm=", 18) == 0)
            s->shields_strip_utm = std::atoi(line + 18) ? 1 : 0;
        else if (std::strncmp(line, "shields_https_upgrade=", 22) == 0) {
            int v = std::atoi(line + 22); s->shields_https_upgrade = (v >= 0 && v <= 2) ? v : 1;
        } else if (std::strncmp(line, "shields_fingerprint=", 20) == 0) {
            int v = std::atoi(line + 20); s->shields_fingerprint = (v >= 0 && v <= 2) ? v : 1;
        } else if (std::strncmp(line, "show_bookmarks_bar=", 19) == 0)
            s->show_bookmarks_bar = std::atoi(line + 19) ? 1 : 0;
        else if (std::strncmp(line, "show_home_shortcuts=", 20) == 0)
            s->show_home_shortcuts = std::atoi(line + 20) ? 1 : 0;
        else if (std::strncmp(line, "custom_wallpaper_path=", 22) == 0 && line[22])
            snprintf(s->custom_wallpaper_path, sizeof(s->custom_wallpaper_path), "%s", line + 22);
        else if (std::strncmp(line, "dpi_bypass=", 11) == 0)
            s->dpi_bypass = std::atoi(line + 11) ? 1 : 0;
        else if (std::strncmp(line, "doh_url=", 8) == 0 && line[8])
            snprintf(s->doh_url, sizeof(s->doh_url), "%s", line + 8);
        else if (std::strncmp(line, "proxy_url=", 10) == 0)
            snprintf(s->proxy_url, sizeof(s->proxy_url), "%s", line + 10);
        else if (std::strncmp(line, "userscripts_enabled=", 20) == 0)
            s->userscripts_enabled = std::atoi(line + 20) ? 1 : 0;
        else if (std::strncmp(line, "wireguard_enabled=", 18) == 0)
            s->wireguard_enabled = std::atoi(line + 18) ? 1 : 0;
        else if (std::strncmp(line, "gpu_video_accel=", 16) == 0)
            s->gpu_video_accel = std::atoi(line + 16) ? 1 : 0;
    }
    std::fclose(f);
    return 1;
}

extern "C" void xc_profile_save_all(const XcBrowserState* st)
{
    if (!st) return;
    save_profiles_list(st);
    char spath[256];
    xc_profile_file_path(st, "settings.ini", spath, sizeof(spath));
    xc_settings_save(&st->settings, spath);
    history_save(st);
    perms_save(st);
    autofill_save(st);
    bookmarks_save(st);
    dismissed_shortcuts_save(st);
}

extern "C" int xc_profile_create(XcBrowserState* st, const char* name, int color_index)
{
    if (!st || !name || !*name || st->profile_count >= XC_MAX_PROFILES) return 0;
    char id[32];
    sanitize_id(name, id, sizeof(id));
    for (int suffix = st->profile_count + 1; ; ++suffix) {
        bool dup = false;
        for (int i = 0; i < st->profile_count; ++i) {
            if (std::strcmp(st->profiles[i].id, id) == 0) {
                dup = true;
                break;
            }
        }
        if (!dup) break;
        snprintf(id, sizeof(id), "p%d", suffix);
    }
    XcProfileInfo* pr = &st->profiles[st->profile_count++];
    snprintf(pr->id, sizeof(pr->id), "%s", id);
    snprintf(pr->name, sizeof(pr->name), "%s", name);
    pr->color_index = (color_index >= 0 && color_index < XC_ACCENT_COUNT) ? color_index : (st->profile_count % XC_ACCENT_COUNT);
    save_profiles_list(st);
    return 1;
}

extern "C" int xc_profile_switch(XcBrowserState* st, const char* profile_id, const char* lang_dir)
{
    if (!st || !profile_id || !*profile_id) return 0;
    int found = -1;
    for (int i = 0; i < st->profile_count; ++i) {
        if (std::strcmp(st->profiles[i].id, profile_id) == 0) { found = i; break; }
    }
    if (found < 0) return 0;
    xc_profile_save_all(st);
    st->active_profile_index = found;
    snprintf(st->settings.active_profile_id, sizeof(st->settings.active_profile_id), "%s", st->profiles[found].id);
    save_profiles_list(st);
    load_active_profile_data(st, lang_dir);
    return 1;
}

extern "C" int xc_profile_delete(XcBrowserState* st, const char* profile_id, const char* lang_dir)
{
    if (!st || !profile_id || std::strcmp(profile_id, "default") == 0 || st->profile_count <= 1) return 0;
    int idx = -1;
    for (int i = 0; i < st->profile_count; ++i) {
        if (std::strcmp(st->profiles[i].id, profile_id) == 0) { idx = i; break; }
    }
    if (idx < 0) return 0;
    bool was_active = (idx == st->active_profile_index);
    for (int i = idx; i + 1 < st->profile_count; ++i)
        st->profiles[i] = st->profiles[i + 1];
    --st->profile_count;
    if (was_active) {
        st->active_profile_index = 0;
        snprintf(st->settings.active_profile_id, sizeof(st->settings.active_profile_id), "%s", st->profiles[0].id);
        load_active_profile_data(st, lang_dir);
    } else if (st->active_profile_index > idx) {
        --st->active_profile_index;
    }
    save_profiles_list(st);
    return 1;
}

extern "C" void xc_history_add(XcBrowserState* st, const char* url, const char* title)
{
    if (!st || !url || !*url) return;
    if (xc_tab_is_incognito(st)) return; /* Incognito tabs never write to browsing history */
    if (starts_with_ci(url, "about:") || starts_with_ci(url, "vela://") || starts_with_ci(url, "vela-action://"))
        return;
    unsigned now_s = (unsigned)std::time(nullptr);
    for (int i = 0; i < st->global_history_count; ++i) {
        if (std::strcmp(st->global_history[i].url, url) == 0) {
            XcHistoryEntry e = st->global_history[i];
            e.visit_count++;
            e.last_visit_sec = now_s;
            if (title && *title) snprintf(e.title, sizeof(e.title), "%s", title);
            for (int j = i; j + 1 < st->global_history_count; ++j)
                st->global_history[j] = st->global_history[j + 1];
            st->global_history[st->global_history_count - 1] = e;
            history_save(st);
            return;
        }
    }
    if (st->global_history_count >= XC_MAX_GLOBAL_HISTORY) {
        for (int j = 0; j + 1 < XC_MAX_GLOBAL_HISTORY; ++j)
            st->global_history[j] = st->global_history[j + 1];
        st->global_history_count = XC_MAX_GLOBAL_HISTORY - 1;
    }
    XcHistoryEntry* e = &st->global_history[st->global_history_count++];
    snprintf(e->url, sizeof(e->url), "%s", url);
    snprintf(e->title, sizeof(e->title), "%s", (title && *title) ? title : url);
    e->visit_count = 1;
    e->last_visit_sec = now_s;
    history_save(st);
}

extern "C" void xc_history_delete(XcBrowserState* st, int index)
{
    if (!st || index < 0 || index >= st->global_history_count) return;
    for (int i = index; i + 1 < st->global_history_count; ++i)
        st->global_history[i] = st->global_history[i + 1];
    --st->global_history_count;
    history_save(st);
}

extern "C" void xc_history_clear(XcBrowserState* st)
{
    if (!st) return;
    st->global_history_count = 0;
    history_save(st);
}

extern "C" void xc_history_clear_since(XcBrowserState* st, unsigned max_age_sec)
{
    if (!st) return;
    if (max_age_sec == 0u) {
        xc_history_clear(st);
        return;
    }
    unsigned now_s = (unsigned)std::time(nullptr);
    int dst = 0;
    for (int i = 0; i < st->global_history_count; ++i) {
        unsigned ts = st->global_history[i].last_visit_sec;
        bool within = (ts == 0u) || (now_s >= ts && (now_s - ts) <= max_age_sec) || (ts > now_s);
        if (!within)
            st->global_history[dst++] = st->global_history[i];
    }
    st->global_history_count = dst;
    history_save(st);
}

extern "C" int xc_bookmark_find(const XcBrowserState* st, const char* url)
{
    if (!st || !url || !*url) return -1;
    for (int i = 0; i < st->bookmark_count; ++i) {
        if (std::strcmp(st->bookmarks[i].url, url) == 0)
            return i;
    }
    return -1;
}

extern "C" int xc_bookmark_toggle(XcBrowserState* st, const char* url, const char* title)
{
    if (!st || !url || !*url) return 0;
    if (starts_with_ci(url, "about:") || starts_with_ci(url, "vela://") || starts_with_ci(url, "vela-action://"))
        return 0;
    int idx = xc_bookmark_find(st, url);
    if (idx >= 0) {
        xc_bookmark_delete(st, idx);
        return 0; /* removed */
    }
    if (st->bookmark_count >= XC_MAX_BOOKMARKS)
        return 0;
    XcBookmarkEntry* b = &st->bookmarks[st->bookmark_count++];
    snprintf(b->url, sizeof(b->url), "%s", url);
    if (title && *title) {
        snprintf(b->title, sizeof(b->title), "%s", title);
    } else {
        char host[128];
        xc_extract_host(url, host, sizeof(host));
        snprintf(b->title, sizeof(b->title), "%s", host[0] ? host : url);
    }
    bookmarks_save(st);
    return 1; /* added */
}

extern "C" void xc_bookmark_delete(XcBrowserState* st, int index)
{
    if (!st || index < 0 || index >= st->bookmark_count) return;
    for (int i = index; i + 1 < st->bookmark_count; ++i)
        st->bookmarks[i] = st->bookmarks[i + 1];
    --st->bookmark_count;
    bookmarks_save(st);
}

extern "C" int xc_shortcut_is_dismissed(const XcBrowserState* st, const char* host)
{
    if (!st || !host || !*host) return 0;
    for (int i = 0; i < st->dismissed_shortcut_count; ++i) {
        if (std::strcmp(st->dismissed_shortcuts[i], host) == 0)
            return 1;
    }
    return 0;
}

extern "C" void xc_shortcut_dismiss(XcBrowserState* st, const char* host)
{
    if (!st || !host || !*host) return;
    if (xc_shortcut_is_dismissed(st, host)) return;
    if (st->dismissed_shortcut_count >= XC_MAX_DISMISSED_SHORTCUTS) return;
    snprintf(st->dismissed_shortcuts[st->dismissed_shortcut_count++], 128, "%s", host);
    dismissed_shortcuts_save(st);
}

extern "C" void xc_shortcut_reset_dismissed(XcBrowserState* st)
{
    if (!st) return;
    st->dismissed_shortcut_count = 0;
    dismissed_shortcuts_save(st);
}

extern "C" void xc_clipboard_push(XcBrowserState* st, const char* text)
{
    if (!st || !text || !*text) return;
    // Deduplicate if already exists
    for (int i = 0; i < st->clipboard_count; ++i) {
        if (std::strcmp(st->clipboard_items[i], text) == 0) {
            char tmp[256];
            snprintf(tmp, sizeof(tmp), "%s", st->clipboard_items[i]);
            for (int j = i; j > 0; --j)
                std::memcpy(st->clipboard_items[j], st->clipboard_items[j - 1], 256);
            std::memcpy(st->clipboard_items[0], tmp, 256);
            return;
        }
    }
    int n = st->clipboard_count < XC_MAX_CLIPBOARD ? st->clipboard_count : (XC_MAX_CLIPBOARD - 1);
    for (int j = n; j > 0; --j)
        std::memcpy(st->clipboard_items[j], st->clipboard_items[j - 1], 256);
    snprintf(st->clipboard_items[0], 256, "%s", text);
    if (st->clipboard_count < XC_MAX_CLIPBOARD)
        st->clipboard_count++;
}

extern "C" const char* xc_clipboard_latest(const XcBrowserState* st)
{
    if (!st || st->clipboard_count <= 0) return "";
    return st->clipboard_items[0];
}

extern "C" void xc_clipboard_clear(XcBrowserState* st)
{
    if (!st) return;
    st->clipboard_count = 0;
}

extern "C" const XcSitePerm* xc_perm_find(const XcBrowserState* st, const char* host)
{
    if (!st || !host || !*host) return nullptr;
    for (int i = 0; i < st->site_perm_count; ++i) {
        if (std::strcmp(st->site_perms[i].host, host) == 0)
            return &st->site_perms[i];
    }
    return nullptr;
}

extern "C" void xc_perm_set(XcBrowserState* st, const char* host, int js, int cookies, int third_party, int clip, int popups, int media)
{
    if (!st || !host || !*host) return;
    for (int i = 0; i < st->site_perm_count; ++i) {
        if (std::strcmp(st->site_perms[i].host, host) == 0) {
            st->site_perms[i].js_allow = js;
            st->site_perms[i].cookies_allow = cookies;
            st->site_perms[i].third_party_allow = third_party;
            st->site_perms[i].clipboard_allow = clip;
            st->site_perms[i].popups_allow = popups;
            st->site_perms[i].media_allow = media;
            perms_save(st);
            return;
        }
    }
    if (st->site_perm_count < XC_MAX_SITE_PERMS) {
        XcSitePerm* p = &st->site_perms[st->site_perm_count++];
        snprintf(p->host, sizeof(p->host), "%s", host);
        p->js_allow = js; p->cookies_allow = cookies; p->third_party_allow = third_party;
        p->clipboard_allow = clip; p->popups_allow = popups; p->media_allow = media;
        p->camera_allow = -1; p->mic_allow = -1; p->geo_allow = -1; p->shields_override = -1;
        perms_save(st);
    }
}

extern "C" void xc_perm_set_hw(XcBrowserState* st, const char* host, int camera, int mic, int geo, int shields_ov)
{
    if (!st || !host || !*host) return;
    for (int i = 0; i < st->site_perm_count; ++i) {
        if (std::strcmp(st->site_perms[i].host, host) == 0) {
            if (camera != -2) st->site_perms[i].camera_allow = camera;
            if (mic != -2) st->site_perms[i].mic_allow = mic;
            if (geo != -2) st->site_perms[i].geo_allow = geo;
            if (shields_ov != -2) st->site_perms[i].shields_override = shields_ov;
            perms_save(st);
            return;
        }
    }
    if (st->site_perm_count < XC_MAX_SITE_PERMS) {
        XcSitePerm* p = &st->site_perms[st->site_perm_count++];
        snprintf(p->host, sizeof(p->host), "%s", host);
        p->js_allow = -1; p->cookies_allow = -1; p->third_party_allow = -1;
        p->clipboard_allow = -1; p->popups_allow = -1; p->media_allow = -1;
        p->camera_allow = (camera != -2) ? camera : -1;
        p->mic_allow = (mic != -2) ? mic : -1;
        p->geo_allow = (geo != -2) ? geo : -1;
        p->shields_override = (shields_ov != -2) ? shields_ov : -1;
        perms_save(st);
    }
}

extern "C" void xc_sanitize_fatx_filename(const char* raw_name, char* out_name, size_t out_cap)
{
    if (!out_name || out_cap < 8) return;
    const char* base = raw_name ? raw_name : "download.bin";
    const char* slash = std::strrchr(base, '/');
    if (slash && slash[1]) base = slash + 1;
    const char* bslash = std::strrchr(base, '\\');
    if (bslash && bslash[1]) base = bslash + 1;

    char clean[128];
    size_t n = 0;
    for (const char* p = base; *p && *p != '?' && *p != '#' && n + 1 < sizeof(clean); ++p) {
        unsigned char c = (unsigned char)*p;
        if (std::isalnum(c) || c == '.' || c == '-' || c == '_') clean[n++] = (char)c;
        else clean[n++] = '_';
    }
    clean[n] = 0;
    if (n == 0) snprintf(clean, sizeof(clean), "download.bin");

    // Xbox 360 FATX max filename length is 42 characters! Preserve extension.
    size_t max_len = (out_cap - 1 < 40) ? (out_cap - 1) : 40;
    if (std::strlen(clean) <= max_len) {
        snprintf(out_name, out_cap, "%s", clean);
        return;
    }
    const char* dot = std::strrchr(clean, '.');
    if (dot && std::strlen(dot) <= 10 && dot > clean) {
        size_t ext_len = std::strlen(dot);
        size_t stem_keep = max_len > ext_len ? (max_len - ext_len) : 1;
        std::memcpy(out_name, clean, stem_keep);
        snprintf(out_name + stem_keep, out_cap - stem_keep, "%s", dot);
    } else {
        std::memcpy(out_name, clean, max_len);
        out_name[max_len] = 0;
    }
}

extern "C" void xc_download_dir_path(const XcBrowserState* st, char* out_dir, size_t out_cap)
{
    int mode = st ? st->settings.download_dir_mode : 0;
    if (mode == 1) snprintf(out_dir, out_cap, "Hdd1:\\Downloads");
    else if (mode == 2) snprintf(out_dir, out_cap, "Usb0:\\Downloads");
    else snprintf(out_dir, out_cap, "game:\\Downloads");
}

extern "C" int xc_download_add(XcBrowserState* st, const char* url, const char* filename, const char* dest_path)
{
    if (!st) return -1;
    if (st->download_count >= XC_MAX_DOWNLOADS) {
        for (int i = 0; i + 1 < XC_MAX_DOWNLOADS; ++i)
            st->downloads[i] = st->downloads[i + 1];
        st->download_count = XC_MAX_DOWNLOADS - 1;
    }
    int idx = st->download_count++;
    XcDownloadEntry* d = &st->downloads[idx];
    std::memset(d, 0, sizeof(*d));
    snprintf(d->url, sizeof(d->url), "%s", url ? url : "");
    snprintf(d->filename, sizeof(d->filename), "%s", filename ? filename : "download.bin");
    snprintf(d->dest_path, sizeof(d->dest_path), "%s", dest_path ? dest_path : "");
    d->status = 0;
    return idx;
}

extern "C" void xc_download_update(XcBrowserState* st, int idx, unsigned done_bytes, unsigned total_bytes, int status)
{
    if (!st || idx < 0 || idx >= st->download_count) return;
    st->downloads[idx].done_bytes = done_bytes;
    st->downloads[idx].total_bytes = total_bytes;
    st->downloads[idx].status = status;
    if (status == 0) {
        st->active_download_pct = (total_bytes > 0) ? (int)((done_bytes * 100ull) / total_bytes) : 0;
    } else {
        st->active_download_pct = -1;
    }
}

extern "C" void xc_download_delete(XcBrowserState* st, int idx)
{
    if (!st || idx < 0 || idx >= st->download_count) return;
    for (int i = idx; i + 1 < st->download_count; ++i)
        st->downloads[i] = st->downloads[i + 1];
    --st->download_count;
}

extern "C" void xc_download_clear(XcBrowserState* st)
{
    if (!st) return;
    st->download_count = 0;
    st->active_download_pct = -1;
}

extern "C" void xc_perm_delete(XcBrowserState* st, int index)
{
    if (!st || index < 0 || index >= st->site_perm_count) return;
    for (int i = index; i + 1 < st->site_perm_count; ++i)
        st->site_perms[i] = st->site_perms[i + 1];
    --st->site_perm_count;
    perms_save(st);
}

extern "C" int xc_autofill_add(XcBrowserState* st, int kind, const char* domain, const char* label,
                               const char* f1, const char* f2, const char* f3)
{
    if (!st || st->autofill_count >= XC_MAX_AUTOFILL) return 0;
    XcAutofillEntry* a = &st->autofill[st->autofill_count++];
    a->kind = kind;
    snprintf(a->domain, sizeof(a->domain), "%s", domain ? domain : "");
    snprintf(a->label, sizeof(a->label), "%s", label ? label : "");
    snprintf(a->field1, sizeof(a->field1), "%s", f1 ? f1 : "");
    snprintf(a->field2, sizeof(a->field2), "%s", f2 ? f2 : "");
    snprintf(a->field3, sizeof(a->field3), "%s", f3 ? f3 : "");
    autofill_save(st);
    return 1;
}

extern "C" void xc_autofill_delete(XcBrowserState* st, int index)
{
    if (!st || index < 0 || index >= st->autofill_count) return;
    for (int i = index; i + 1 < st->autofill_count; ++i)
        st->autofill[i] = st->autofill[i + 1];
    --st->autofill_count;
    autofill_save(st);
}

extern "C" void xc_autofill_clear(XcBrowserState* st)
{
    if (!st) return;
    st->autofill_count = 0;
    autofill_save(st);
}

extern "C" int xc_storage_set(const char* path, const char* origin, const char* key, const char* value)
{
    if (!path || !origin || !key || !value) return 0;
    FILE* f = std::fopen(path, "ab");
    if (!f) return 0;
    std::fprintf(f, "%s|%s=%s\n", origin, key, value);
    std::fclose(f);
    return 1;
}

extern "C" int xc_storage_get(const char* path, const char* origin, const char* key, char* out_val, size_t out_cap)
{
    if (!path || !origin || !key || !out_val || out_cap == 0) return 0;
    FILE* f = std::fopen(path, "rb");
    if (!f) return 0;
    char prefix[256];
    snprintf(prefix, sizeof(prefix), "%s|%s=", origin, key);
    size_t plen = std::strlen(prefix);
    char line[640];
    int found = 0;
    while (std::fgets(line, sizeof(line), f)) {
        trim_crlf(line);
        if (std::strncmp(line, prefix, plen) == 0) {
            snprintf(out_val, out_cap, "%s", line + plen);
            found = 1;
        }
    }
    std::fclose(f);
    return found;
}

extern "C" int xc_storage_clear_all(const char* path)
{
    if (!path) return 0;
    FILE* f = std::fopen(path, "wb");
    if (!f) return 0;
    std::fclose(f);
    return 1;
}
