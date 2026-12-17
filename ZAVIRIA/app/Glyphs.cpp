#include "Glyphs.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace {
    // ---------------------------------------------------------------- значки: (первый слой, второй слой, как красить)
    // mode 0 — первый слой 100 %, второй 42 %; 1 — первый 42 %, второй 100 %; 2 — первый 42 %, второй цветом поверхности (вырез)
    struct Def { const char* a; const char* b; int mode; };
    const Def kDefs[static_cast<int>(Glyphs::Id::kCount)] = {
        // Voice
        { R"(<rect x="8.5" y="2.5" width="7" height="12" rx="3.5"/>)", R"(<path d="M5 11a7 7 0 0 0 14 0h-2.2a4.8 4.8 0 0 1-9.6 0z"/><rect x="11" y="17.5" width="2" height="4" rx="1"/>)", 0 },
        // Ai
        { R"(<path d="M10.5 2.5c.7 5.2 3 7.5 8.2 8.2-5.2.7-7.5 3-8.2 8.2-.7-5.2-3-7.5-8.2-8.2 5.2-.7 7.5-3 8.2-8.2z"/>)", R"(<path d="M18.5 14.5c.3 2 1.2 2.9 3.2 3.2-2 .3-2.9 1.2-3.2 3.2-.3-2-1.2-2.9-3.2-3.2 2-.3 2.9-1.2 3.2-3.2z"/><circle cx="5" cy="18.5" r="1.8"/>)", 0 },
        // Look
        { R"(<path d="M12 2.8a9.2 9.2 0 1 0 0 18.4c1.6 0 2.2-1 2.2-2 0-1.4-1.3-1.7-1.3-2.9 0-1 .8-1.7 1.9-1.7h2.2c2.3 0 4.2-1.7 4.2-4.4C21.2 6.2 17.2 2.8 12 2.8z"/>)", R"(<circle cx="7.4" cy="11" r="1.5"/><circle cx="10" cy="7" r="1.5"/><circle cx="15" cy="7.3" r="1.5"/>)", 0 },
        // Widgets
        { R"(<rect x="3" y="3" width="8" height="8" rx="2.6"/><rect x="13" y="13" width="8" height="8" rx="2.6"/>)", R"(<rect x="13" y="3" width="8" height="8" rx="4"/><rect x="3" y="13" width="8" height="8" rx="2.6"/>)", 0 },
        // Island
        { R"(<rect x="3" y="4" width="18" height="7" rx="3.5"/>)", R"(<rect x="3" y="13.5" width="18" height="6.5" rx="2.4"/>)", 0 },
        // Pie
        { R"(<path d="M12 3a9 9 0 0 1 9 9h-9z"/>)", R"(<path d="M10.5 4.6V13.5h8.9A8.9 8.9 0 1 1 10.5 4.6z"/>)", 0 },
        // Translate
        { R"(<path d="M3 5.5A2.5 2.5 0 0 1 5.5 3h7A2.5 2.5 0 0 1 15 5.5v5a2.5 2.5 0 0 1-2.5 2.5H8l-3.5 3v-3A2.5 2.5 0 0 1 3 10.5z"/>)", R"(<path d="M16.5 9h2A2.5 2.5 0 0 1 21 11.5v5a2.5 2.5 0 0 1-1.5 2.3V21l-3-2h-4A2.5 2.5 0 0 1 10 16.5V15h2.5a4 4 0 0 0 4-4z"/>)", 0 },
        // Phone
        { R"(<rect x="6" y="2.5" width="12" height="19" rx="3.2"/>)", R"(<rect x="10" y="18" width="4" height="1.4" rx=".7"/>)", 1 },
        // Shield
        { R"(<path d="M12 2.5 4.5 5.4v5.8c0 4.8 3.2 8.5 7.5 10.3 4.3-1.8 7.5-5.5 7.5-10.3V5.4z"/>)", R"(<path d="M10.6 13.8 8.4 11.6l-1.3 1.3 3.5 3.5 6.4-6.4-1.3-1.3z"/>)", 1 },
        // Gear
        { R"(<path fill-rule="evenodd" d="M12 9a3 3 0 1 0 0 6 3 3 0 0 0 0-6zM10.3 2.5h3.4l.5 2.6 1.6.9 2.5-.9 1.7 2.9-2 1.8v1.9l2 1.8-1.7 2.9-2.5-.9-1.6.9-.5 2.6h-3.4l-.5-2.6-1.6-.9-2.5.9-1.7-2.9 2-1.8v-1.9l-2-1.8 1.7-2.9 2.5.9 1.6-.9z"/>)", R"(<circle cx="12" cy="12" r="3"/>)", 0 },
        // Info
        { R"(<circle cx="12" cy="12" r="9.2"/>)", R"(<rect x="11" y="10.3" width="2" height="7" rx="1"/><circle cx="12" cy="7.4" r="1.25"/>)", 1 },
        // Bell
        { R"(<path d="M12 2.8a6.2 6.2 0 0 0-6.2 6.2v3.6L4 15.8V17h16v-1.2l-1.8-3.2V9A6.2 6.2 0 0 0 12 2.8z"/>)", R"(<path d="M9.2 18.5h5.6a2.8 2.8 0 0 1-5.6 0z"/>)", 0 },
        // Keys
        { R"(<rect x="2.5" y="6" width="19" height="12" rx="3"/>)", R"(<rect x="5.5" y="9" width="2.2" height="2.2" rx=".6"/><rect x="9" y="9" width="2.2" height="2.2" rx=".6"/><rect x="12.5" y="9" width="2.2" height="2.2" rx=".6"/><rect x="16" y="9" width="2.2" height="2.2" rx=".6"/><rect x="7.5" y="13" width="9" height="2" rx="1"/>)", 1 },
        // Music
        { R"(<path d="M9 5.5 19.5 3v12.3a2.8 2.8 0 1 1-2-2.7V7.3L11 8.9v8.4a2.8 2.8 0 1 1-2-2.7z"/>)", R"(<path d="M9 5.5 19.5 3v4.3L9 9.8z"/>)", 0 },
        // Globe
        { R"(<circle cx="12" cy="12" r="9.2"/>)", R"(<path d="M12 3c2.4 2.4 3.6 5.4 3.6 9S14.4 18.6 12 21c-2.4-2.4-3.6-5.4-3.6-9S9.6 5.4 12 3zM3.2 11h17.6v2H3.2z"/>)", 1 },
        // Theme
        { R"(<circle cx="12" cy="12" r="9.2"/>)", R"(<path d="M12 2.8a9.2 9.2 0 0 1 0 18.4z"/>)", 1 },
        // Power
        { R"(<path d="M12 4a8.5 8.5 0 1 1-5.2 1.8l1.4 1.6A6.3 6.3 0 1 0 15.8 7.4l1.4-1.6A8.5 8.5 0 0 0 12 4z"/>)", R"(<rect x="10.9" y="2" width="2.2" height="9" rx="1.1"/>)", 0 },
        // Download
        { R"(<path d="M4 15.5h4.2l1.5 2h4.6l1.5-2H20v2.5a3 3 0 0 1-3 3H7a3 3 0 0 1-3-3z"/>)", R"(<path d="M10.9 3h2.2v7.8l2.6-2.6 1.5 1.5L12 14.9 6.8 9.7l1.5-1.5 2.6 2.6z"/>)", 0 },
        // Folder
        { R"(<path d="M2.5 7.5A2.5 2.5 0 0 1 5 5h4.2l2 2.2H19a2.5 2.5 0 0 1 2.5 2.5v7.8A2.5 2.5 0 0 1 19 20H5a2.5 2.5 0 0 1-2.5-2.5z"/>)", R"(<path d="M2.5 7.5A2.5 2.5 0 0 1 5 5h4.2l2 2.2H5z"/>)", 0 },
        // User
        { R"(<circle cx="12" cy="8.2" r="4.3"/>)", R"(<path d="M3.8 20.2c.7-4 4-6.2 8.2-6.2s7.5 2.2 8.2 6.2z"/>)", 0 },
        // Timer
        { R"(<circle cx="12" cy="13.2" r="8"/>)", R"(<rect x="9.5" y="2" width="5" height="2" rx="1"/><polyline points="12,8.5 12,13.5 15,15.2" stroke-width="2"/>)", 1 },
        // Weather
        { R"(<path d="M7.5 19.5a4.5 4.5 0 0 1-.6-9 6 6 0 0 1 11.5 1.7 3.7 3.7 0 0 1-.6 7.3z"/>)", R"(<circle cx="7" cy="7" r="3.4"/>)", 0 },
        // Eye
        { R"(<path d="M12 5C6.8 5 3.4 9 2.2 12c1.2 3 4.6 7 9.8 7s8.6-4 9.8-7C20.6 9 17.2 5 12 5z"/>)", R"(<circle cx="12" cy="12" r="3.3"/>)", 1 },
        // Scenario
        { R"(<rect x="3" y="3.5" width="8" height="7" rx="2.4"/><rect x="13" y="13.5" width="8" height="7" rx="2.4"/>)", R"(<path d="M7 10.5v2.5a2 2 0 0 0 2 2h4v-2H9v-2.5z"/>)", 0 },
        // Sound
        { R"(<path d="M3 9.5A1.5 1.5 0 0 1 4.5 8H7l4.6-4v16L7 16H4.5A1.5 1.5 0 0 1 3 14.5z"/>)", R"(<path d="M14.6 8.2a5 5 0 0 1 0 7.6l-1.4-1.5a3 3 0 0 0 0-4.6zM17.4 5.4a9 9 0 0 1 0 13.2l-1.4-1.5a7 7 0 0 0 0-10.2z"/>)", 0 },
        // Font
        { R"(<path fill-rule="evenodd" d="M10.6 4h2.8l5.6 15h-2.5l-1.4-3.9H8.9L7.5 19H5zm-.9 9h4.6L12 6.6z"/>)", R"(<rect x="3" y="20" width="18" height="1.6" rx=".8"/>)", 0 },
        // Heart
        { R"(<path d="M12 20.3S3 15 3 9a4.8 4.8 0 0 1 9-2.4A4.8 4.8 0 0 1 21 9c0 6-9 11.3-9 11.3z"/>)", R"(<polyline points="7.6,6.5 6.6,6.75 5.85,7.3 5.35,8.1 5.2,9" stroke-width="1.6"/>)", 0 },
        // Chip
        { R"(<rect x="5.5" y="5.5" width="13" height="13" rx="3"/>)", R"(<rect x="8" y="2.5" width="1.6" height="2.4"/><rect x="11.2" y="2.5" width="1.6" height="2.4"/><rect x="14.4" y="2.5" width="1.6" height="2.4"/><rect x="8" y="19.1" width="1.6" height="2.4"/><rect x="11.2" y="19.1" width="1.6" height="2.4"/><rect x="14.4" y="19.1" width="1.6" height="2.4"/><rect x="2.5" y="8" width="2.4" height="1.6"/><rect x="2.5" y="11.2" width="2.4" height="1.6"/><rect x="2.5" y="14.4" width="2.4" height="1.6"/><rect x="19.1" y="8" width="2.4" height="1.6"/><rect x="19.1" y="11.2" width="2.4" height="1.6"/><rect x="19.1" y="14.4" width="2.4" height="1.6"/>)", 0 },
        // Wallpaper
        { R"(<rect x="2.5" y="4" width="19" height="16" rx="3.2"/>)", R"(<path d="M5 17.5l4.2-5 3 3.4 2.3-2.4 4.5 4z"/><circle cx="15.8" cy="8.6" r="1.7"/>)", 1 },
        // Chat
        { R"(<path d="M4 6.5A3 3 0 0 1 7 3.5h10a3 3 0 0 1 3 3v7a3 3 0 0 1-3 3h-6.2L6 20.3v-3.8a3 3 0 0 1-2-2.9z"/>)", R"(<circle cx="8.6" cy="10" r="1.3"/><circle cx="12" cy="10" r="1.3"/><circle cx="15.4" cy="10" r="1.3"/>)", 1 },
        // Telegram
        { R"(<circle cx="12" cy="12" r="9.2"/>)", R"(<path d="M16.9 7.4 15.2 16c-.1.5-.5.7-.9.4l-2.6-1.9-1.3 1.2c-.1.1-.3.3-.5.3l.2-2.6 4.8-4.4c.2-.2 0-.3-.3-.1l-5.9 3.7-2.5-.8c-.5-.2-.5-.5.1-.8l9.8-3.8c.5-.2.9.1.8.8z"/>)", 2 },
        // Trash
        { R"(<path d="M5.5 7h13l-1 12.3a2 2 0 0 1-2 1.7h-7a2 2 0 0 1-2-1.7z"/>)", R"(<rect x="3.5" y="4.5" width="17" height="2" rx="1"/><rect x="9.5" y="2.5" width="5" height="2" rx="1"/>)", 0 },
        // ---- свои, в том же стиле
        // Overlay — окно поверх окна
        { R"(<rect x="3" y="8" width="14" height="12.5" rx="3"/>)", R"(<path d="M7 7a3 3 0 0 1 3-3h8a3 3 0 0 1 3 3v6a3 3 0 0 1-3 3h-.5V11a4 4 0 0 0-4-4z"/>)", 0 },
        // Layers
        { R"(<path d="M12 3 21.5 8.2 12 13.4 2.5 8.2z"/>)", R"(<path d="M4.3 11.8 12 16l7.7-4.2 1.8 1L12 18 2.5 12.8zM4.3 15.4 12 19.6l7.7-4.2 1.8 1L12 21.6 2.5 16.4z"/>)", 0 },
        // Pin
        { R"(<path d="M12 2.5a7 7 0 0 0-7 7c0 4.6 7 12 7 12s7-7.4 7-12a7 7 0 0 0-7-7z"/>)", R"(<circle cx="12" cy="9.5" r="2.6"/>)", 0 },
        // Ruler
        { R"(<rect x="2.5" y="8" width="19" height="8" rx="2"/>)", R"(<rect x="6" y="8" width="1.6" height="4" rx=".8"/><rect x="9.5" y="8" width="1.6" height="2.6" rx=".8"/><rect x="13" y="8" width="1.6" height="4" rx=".8"/><rect x="16.5" y="8" width="1.6" height="2.6" rx=".8"/>)", 0 },
        // Compass
        { R"(<circle cx="12" cy="12" r="9.2"/>)", R"(<path d="M15.8 8.2 13.4 13.4 8.2 15.8l2.4-5.2z"/>)", 1 },
        // Lyrics — строки и нота
        { R"(<rect x="3.5" y="5" width="11" height="2" rx="1"/><rect x="3.5" y="9.5" width="11" height="2" rx="1"/><rect x="3.5" y="14" width="7" height="2" rx="1"/>)", R"(<path d="M17 8.5v7.8a2.5 2.5 0 1 1-1.8-2.4V6.5h4.6v2z"/>)", 0 },
        // Target
        { R"(<circle cx="12" cy="12" r="9.2"/>)", R"(<path fill-rule="evenodd" d="M12 6.2a5.8 5.8 0 1 0 0 11.6 5.8 5.8 0 0 0 0-11.6zm0 2a3.8 3.8 0 1 1 0 7.6 3.8 3.8 0 0 1 0-7.6z"/><circle cx="12" cy="12" r="1.8"/>)", 1 },
        // Battery
        { R"(<rect x="2.5" y="7" width="17" height="10" rx="2.6"/><rect x="20" y="10" width="1.8" height="4" rx=".9"/>)", R"(<rect x="5" y="9.5" width="9" height="5" rx="1.2"/>)", 1 },
        // Clock
        { R"(<circle cx="12" cy="12" r="9.2"/>)", R"(<polyline points="12,7 12,12 15.5,14" stroke-width="2.2"/>)", 1 },
        // Wave
        { R"(<rect x="3" y="9" width="2.4" height="6" rx="1.2"/><rect x="11" y="4" width="2.4" height="16" rx="1.2"/><rect x="19" y="8" width="2.4" height="8" rx="1.2"/>)", R"(<rect x="7" y="6.5" width="2.4" height="11" rx="1.2"/><rect x="15" y="9.5" width="2.4" height="5" rx="1.2"/>)", 0 },
        // Search
        { R"(<circle cx="10.5" cy="10.5" r="7"/>)", R"(<path d="M15.6 14.2l5.6 5.6-1.6 1.6-5.6-5.6z"/>)", 1 },
        // Rocket
        { R"(<path d="M12 2.5c3.2 2 5 5.6 5 9.5v4.5H7V12c0-3.9 1.8-7.5 5-9.5z"/>)", R"(<path d="M7 12.5 4 15.5v3.5l3-1.5zM17 12.5l3 3v3.5l-3-1.5zM10 18h4l-.8 3.5h-2.4z"/>)", 0 },
        // Moon
        { R"(<path d="M14.5 3.2a8.8 8.8 0 1 0 6.3 11.6A7.2 7.2 0 0 1 14.5 3.2z"/>)", R"(<circle cx="18.5" cy="5.5" r="1.4"/><circle cx="21" cy="9.6" r=".9"/>)", 0 },
        // Cap — обучение
        { R"(<path d="M12 4 1.8 9 12 14l10.2-5z"/>)", R"(<path d="M6 11.6v4.2c0 1.6 2.7 3.2 6 3.2s6-1.6 6-3.2v-4.2L12 14.6z"/>)", 0 },
        // Tag
        { R"(<path d="M3 4.5A1.5 1.5 0 0 1 4.5 3h7.1l9.4 9.4-8.6 8.6L3 11.6z"/>)", R"(<circle cx="7.6" cy="7.6" r="1.7"/>)", 0 },
        // Lock
        { R"(<rect x="4.5" y="10" width="15" height="11" rx="3"/>)", R"(<path d="M7.5 10V7.5a4.5 4.5 0 0 1 9 0V10h-2.2V7.5a2.3 2.3 0 0 0-4.6 0V10z"/>)", 0 },
        // Screen
        { R"(<rect x="2.5" y="4" width="19" height="13" rx="2.6"/>)", R"(<rect x="8" y="19" width="8" height="2" rx="1"/><rect x="11" y="17" width="2" height="2.5"/>)", 0 },
        // Sun
        { R"(<circle cx="12" cy="12" r="4.6"/>)", R"(<circle cx="12" cy="3.5" r="1.4"/><circle cx="12" cy="20.5" r="1.4"/><circle cx="3.5" cy="12" r="1.4"/><circle cx="20.5" cy="12" r="1.4"/><circle cx="6" cy="6" r="1.4"/><circle cx="18" cy="6" r="1.4"/><circle cx="6" cy="18" r="1.4"/><circle cx="18" cy="18" r="1.4"/>)", 0 },
        // Camera
        { R"(<path d="M3 8.5A2.5 2.5 0 0 1 5.5 6h2l1.5-2h6l1.5 2h2A2.5 2.5 0 0 1 21 8.5v9a2.5 2.5 0 0 1-2.5 2.5h-13A2.5 2.5 0 0 1 3 17.5z"/>)", R"(<circle cx="12" cy="13" r="3.6"/>)", 0 },
        // Game
        { R"(<path d="M7 7h10a5 5 0 0 1 4.9 6l-.8 4a2.6 2.6 0 0 1-4.4 1.2L14.3 16H9.7l-2.4 2.2a2.6 2.6 0 0 1-4.4-1.2l-.8-4A5 5 0 0 1 7 7z"/>)", R"(<rect x="6.2" y="10.4" width="4.6" height="1.6" rx=".8"/><rect x="7.7" y="8.9" width="1.6" height="4.6" rx=".8"/><circle cx="16" cy="10" r="1.1"/><circle cx="17.6" cy="12.6" r="1.1"/>)", 0 },
        // Check
        { R"(<circle cx="12" cy="12" r="9.2"/>)", R"(<path d="M10.4 15.6 6.9 12.1l1.4-1.4 2.1 2.1 5.2-5.2 1.4 1.4z"/>)", 1 },
        // Close
        { R"(<circle cx="12" cy="12" r="9.2"/>)", R"(<path d="M8.5 7.1 12 10.6l3.5-3.5 1.4 1.4-3.5 3.5 3.5 3.5-1.4 1.4-3.5-3.5-3.5 3.5-1.4-1.4 3.5-3.5-3.5-3.5z"/>)", 1 },
        // Star
        { R"(<path d="M12 2.8l2.8 5.8 6.3.9-4.6 4.4 1.1 6.3L12 17.2l-5.6 3 1.1-6.3-4.6-4.4 6.3-.9z"/>)", R"(<circle cx="12" cy="12" r="2.2"/>)", 0 },
        // Cloud
        { R"(<path d="M7 19a4.5 4.5 0 0 1-.6-9A6 6 0 0 1 17.9 9.3 4.9 4.9 0 0 1 17.5 19z"/>)", R"(<rect x="8" y="14" width="8" height="1.8" rx=".9"/>)", 0 },
        // Link
        { R"(<path d="M9.2 16.6l-1.4 1.4a3.2 3.2 0 0 1-4.5-4.5l3.5-3.5a3.2 3.2 0 0 1 4.5 0l-1.4 1.4a1.2 1.2 0 0 0-1.7 0l-3.5 3.5a1.2 1.2 0 0 0 1.7 1.7l1.4-1.4z"/>)", R"(<path d="M14.8 7.4l1.4-1.4a3.2 3.2 0 0 1 4.5 4.5l-3.5 3.5a3.2 3.2 0 0 1-4.5 0l1.4-1.4a1.2 1.2 0 0 0 1.7 0l3.5-3.5a1.2 1.2 0 0 0-1.7-1.7l-1.4 1.4z"/><rect x="8.2" y="10.9" width="7.6" height="2.2" rx="1.1"/>)", 0 },
        // Key
        { R"(<circle cx="8" cy="12" r="5.5"/>)", R"(<path d="M12.5 11h9v2.6h-2V16h-2v-2.4h-5z"/>)", 0 },
        // Refresh
        { R"(<path d="M12 4a8 8 0 0 1 7.4 5H17v2h6V5h-2v2.2A10 10 0 0 0 2 12h2a8 8 0 0 1 8-8z"/>)", R"(<path d="M12 20a8 8 0 0 1-7.4-5H7v-2H1v6h2v-2.2A10 10 0 0 0 22 12h-2a8 8 0 0 1-8 8z"/>)", 0 },
        // Doc
        { R"(<path d="M6.5 2.5h7.5l5 5V19a2.5 2.5 0 0 1-2.5 2.5h-10A2.5 2.5 0 0 1 4 19V5a2.5 2.5 0 0 1 2.5-2.5z"/>)", R"(<rect x="7.5" y="11" width="9" height="1.6" rx=".8"/><rect x="7.5" y="14.5" width="6" height="1.6" rx=".8"/>)", 0 },
        // Sliders
        { R"(<rect x="3" y="6" width="18" height="2" rx="1"/><rect x="3" y="15.5" width="18" height="2" rx="1"/>)", R"(<circle cx="9" cy="7" r="2.8"/><circle cx="15" cy="16.5" r="2.8"/>)", 1 },
        // Mute
        { R"(<path d="M3 9.5A1.5 1.5 0 0 1 4.5 8H7l4.6-4v16L7 16H4.5A1.5 1.5 0 0 1 3 14.5z"/>)", R"(<path d="M15 9.1l1.4-1.4 2.3 2.3 2.3-2.3 1.4 1.4-2.3 2.3 2.3 2.3-1.4 1.4-2.3-2.3-2.3 2.3L15 13.7l2.3-2.3z"/>)", 0 },
        // Plus
        { R"(<circle cx="12" cy="12" r="9.2"/>)", R"(<rect x="11" y="6.5" width="2" height="11" rx="1"/><rect x="6.5" y="11" width="11" height="2" rx="1"/>)", 1 },
        // Headphones
        { R"(<path d="M3 15v-3a9 9 0 0 1 18 0v3h-2.2v-3a6.8 6.8 0 0 0-13.6 0v3z"/>)", R"(<rect x="2.5" y="13" width="5.5" height="8.5" rx="2.2"/><rect x="16" y="13" width="5.5" height="8.5" rx="2.2"/>)", 0 },
        // Speaker
        { R"(<rect x="5" y="2.5" width="14" height="19" rx="3.2"/>)", R"(<circle cx="12" cy="14.5" r="3.6"/><circle cx="12" cy="7.2" r="1.6"/>)", 0 },
    };

    // ---------------------------------------------------------------- мини-разбор SVG: rect, circle, path (M L H V C S Q T A Z), polyline
    using Poly = std::vector<float>; // x0 y0 x1 y1 …
    struct Parsed { std::vector<Poly> fills; std::vector<bool> holes; std::vector<Poly> strokes; std::vector<float> widths; };

    std::string Attr(const std::string& tag, const char* name) {
        const std::string key = std::string(" ") + name + "=\"";
        const size_t at = tag.find(key);
        if (at == std::string::npos) return {};
        const size_t from = at + key.size(), to = tag.find('"', from);
        return tag.substr(from, to - from);
    }
    float Num(const std::string& tag, const char* name, float def = 0) { const std::string v = Attr(tag, name); return v.empty() ? def : std::strtof(v.c_str(), nullptr); }

    void Arc(Poly& out, float cx, float cy, float rx, float ry, float a0, float a1, int segs) {
        for (int i = 1; i <= segs; ++i) { const float t = a0 + (a1 - a0) * i / segs; out.push_back(cx + std::cos(t) * rx); out.push_back(cy + std::sin(t) * ry); }
    }
    Poly RoundRect(float x, float y, float w, float h, float r) {
        r = std::clamp(r, 0.0f, std::min(w, h) * 0.5f);
        Poly p;
        constexpr float kPi = 3.14159265f;
        if (r <= 0.01f) return { x, y, x + w, y, x + w, y + h, x, y + h };
        p.push_back(x + r); p.push_back(y);
        p.push_back(x + w - r); p.push_back(y);
        Arc(p, x + w - r, y + r, r, r, -kPi * 0.5f, 0, 6);
        p.push_back(x + w); p.push_back(y + h - r);
        Arc(p, x + w - r, y + h - r, r, r, 0, kPi * 0.5f, 6);
        p.push_back(x + r); p.push_back(y + h);
        Arc(p, x + r, y + h - r, r, r, kPi * 0.5f, kPi, 6);
        p.push_back(x); p.push_back(y + r);
        Arc(p, x + r, y + r, r, r, kPi, kPi * 1.5f, 6);
        return p;
    }

    struct PathReader {
        const char* s; size_t i = 0;
        void Skip() { while (s[i] == ' ' || s[i] == ',' || s[i] == '\n' || s[i] == '\t') ++i; }
        bool HasNumber() { Skip(); const char c = s[i]; return c == '-' || c == '+' || c == '.' || (c >= '0' && c <= '9'); }
        float Number() {
            Skip();
            const size_t start = i;
            if (s[i] == '-' || s[i] == '+') ++i;
            bool dot = false;
            while ((s[i] >= '0' && s[i] <= '9') || (s[i] == '.' && !dot)) { if (s[i] == '.') dot = true; ++i; }
            if (s[i] == 'e' || s[i] == 'E') { ++i; if (s[i] == '-' || s[i] == '+') ++i; while (s[i] >= '0' && s[i] <= '9') ++i; }
            return std::strtof(std::string(s + start, i - start).c_str(), nullptr);
        }
        float Flag() { Skip(); const float v = s[i] == '1' ? 1.0f : 0.0f; ++i; return v; } // флаги дуги пишут слитно: «0 0 1» и «001»
    };

    void Bezier(Poly& p, float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3) {
        for (int k = 1; k <= 10; ++k) {
            const float t = k / 10.0f, u = 1 - t;
            p.push_back(u * u * u * x0 + 3 * u * u * t * x1 + 3 * u * t * t * x2 + t * t * t * x3);
            p.push_back(u * u * u * y0 + 3 * u * u * t * y1 + 3 * u * t * t * y2 + t * t * t * y3);
        }
    }
    // дуга SVG (из конечных точек) → центр и углы (W3C SVG, приложение F.6)
    void SvgArc(Poly& p, float x1, float y1, float rx, float ry, float rot, bool large, bool sweep, float x2, float y2) {
        constexpr float kPi = 3.14159265f;
        if (rx == 0 || ry == 0) { p.push_back(x2); p.push_back(y2); return; }
        rx = std::fabs(rx); ry = std::fabs(ry);
        const float phi = rot * kPi / 180.0f, cp = std::cos(phi), sp = std::sin(phi);
        const float dx = (x1 - x2) * 0.5f, dy = (y1 - y2) * 0.5f;
        const float x1p = cp * dx + sp * dy, y1p = -sp * dx + cp * dy;
        float lam = (x1p * x1p) / (rx * rx) + (y1p * y1p) / (ry * ry);
        if (lam > 1) { rx *= std::sqrt(lam); ry *= std::sqrt(lam); }
        const float num = rx * rx * ry * ry - rx * rx * y1p * y1p - ry * ry * x1p * x1p, den = rx * rx * y1p * y1p + ry * ry * x1p * x1p;
        float coef = den > 0 ? std::sqrt(std::max(0.0f, num / den)) : 0.0f;
        if (large == sweep) coef = -coef;
        const float cxp = coef * rx * y1p / ry, cyp = -coef * ry * x1p / rx;
        const float cx = cp * cxp - sp * cyp + (x1 + x2) * 0.5f, cy = sp * cxp + cp * cyp + (y1 + y2) * 0.5f;
        const auto angle = [](float ux, float uy, float vx, float vy) { return std::atan2(ux * vy - uy * vx, ux * vx + uy * vy); };
        const float t1 = angle(1, 0, (x1p - cxp) / rx, (y1p - cyp) / ry);
        float dt = angle((x1p - cxp) / rx, (y1p - cyp) / ry, (-x1p - cxp) / rx, (-y1p - cyp) / ry);
        if (!sweep && dt > 0) dt -= 2 * kPi;
        if (sweep && dt < 0) dt += 2 * kPi;
        const int segs = std::max(4, static_cast<int>(std::fabs(dt) / (kPi / 12)));
        for (int k = 1; k <= segs; ++k) {
            const float t = t1 + dt * k / segs, ex = rx * std::cos(t), ey = ry * std::sin(t);
            p.push_back(cp * ex - sp * ey + cx); p.push_back(sp * ex + cp * ey + cy);
        }
    }

    float Area(const Poly& p) {
        float a = 0;
        for (size_t i = 0; i + 1 < p.size(); i += 2) {
            const size_t j = (i + 2) % p.size();
            a += p[i] * p[j + 1] - p[j] * p[i + 1];
        }
        return std::fabs(a) * 0.5f;
    }

    void ParsePath(const std::string& d, bool evenodd, Parsed& out) {
        PathReader r{ d.c_str() };
        Poly cur;
        std::vector<Poly> subs;
        float x = 0, y = 0, sx = 0, sy = 0, lcx = 0, lcy = 0; // текущая точка, начало подпути, прошлая ручка
        char cmd = 0, prev = 0;
        auto flush = [&] {
            if (cur.size() >= 6) subs.push_back(cur);
            cur.clear();
        };
        while (true) {
            r.Skip();
            const char c = r.s[r.i];
            if (!c) break;
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) { cmd = c; ++r.i; }
            else if (!r.HasNumber()) { ++r.i; continue; }
            const bool rel = cmd >= 'a';
            const float ox = rel ? x : 0, oy = rel ? y : 0;
            switch (cmd) {
            case 'M': case 'm':
                flush();
                x = ox + r.Number(); y = oy + r.Number(); sx = x; sy = y;
                cur = { x, y };
                cmd = rel ? 'l' : 'L'; // следующие пары — линии
                break;
            case 'L': case 'l': x = ox + r.Number(); y = oy + r.Number(); cur.push_back(x); cur.push_back(y); break;
            case 'H': case 'h': x = ox + r.Number(); cur.push_back(x); cur.push_back(y); break;
            case 'V': case 'v': y = oy + r.Number(); cur.push_back(x); cur.push_back(y); break;
            case 'C': case 'c': {
                const float x1 = ox + r.Number(), y1 = oy + r.Number(), x2 = ox + r.Number(), y2 = oy + r.Number(), x3 = ox + r.Number(), y3 = oy + r.Number();
                Bezier(cur, x, y, x1, y1, x2, y2, x3, y3);
                lcx = x2; lcy = y2; x = x3; y = y3;
                break;
            }
            case 'S': case 's': {
                const bool smooth = prev == 'C' || prev == 'c' || prev == 'S' || prev == 's';
                const float x1 = smooth ? 2 * x - lcx : x, y1 = smooth ? 2 * y - lcy : y;
                const float x2 = ox + r.Number(), y2 = oy + r.Number(), x3 = ox + r.Number(), y3 = oy + r.Number();
                Bezier(cur, x, y, x1, y1, x2, y2, x3, y3);
                lcx = x2; lcy = y2; x = x3; y = y3;
                break;
            }
            case 'Q': case 'q': {
                const float qx = ox + r.Number(), qy = oy + r.Number(), x3 = ox + r.Number(), y3 = oy + r.Number();
                Bezier(cur, x, y, x + 2.0f / 3 * (qx - x), y + 2.0f / 3 * (qy - y), x3 + 2.0f / 3 * (qx - x3), y3 + 2.0f / 3 * (qy - y3), x3, y3);
                lcx = qx; lcy = qy; x = x3; y = y3;
                break;
            }
            case 'A': case 'a': {
                const float rx = r.Number(), ry = r.Number(), rot = r.Number();
                const bool large = r.Flag() > 0.5f, sweep = r.Flag() > 0.5f;
                const float x2 = ox + r.Number(), y2 = oy + r.Number();
                SvgArc(cur, x, y, rx, ry, rot, large, sweep, x2, y2);
                x = x2; y = y2;
                break;
            }
            case 'Z': case 'z': x = sx; y = sy; flush(); break;
            default: ++r.i; break;
            }
            prev = cmd;
        }
        flush();
        // evenodd: самый большой контур — заливка, остальные внутри него — дырки (рисуются после, цветом того, что под ними)
        size_t outer = 0;
        if (evenodd) for (size_t i = 1; i < subs.size(); ++i) if (Area(subs[i]) > Area(subs[outer])) outer = i;
        for (size_t i = 0; i < subs.size(); ++i) if (!evenodd || i == outer) { out.fills.push_back(subs[i]); out.holes.push_back(false); }
        if (evenodd) for (size_t i = 0; i < subs.size(); ++i) if (i != outer) { out.fills.push_back(subs[i]); out.holes.push_back(true); }
    }

    Parsed Parse(const char* svg) {
        Parsed out;
        const std::string s = svg;
        for (size_t at = s.find('<'); at != std::string::npos; at = s.find('<', at + 1)) {
            const size_t end = s.find('>', at);
            if (end == std::string::npos) break;
            const std::string tag = " " + s.substr(at + 1, end - at - 1);
            if (tag.rfind(" rect", 0) == 0) {
                out.fills.push_back(RoundRect(Num(tag, "x"), Num(tag, "y"), Num(tag, "width"), Num(tag, "height"), Num(tag, "rx")));
                out.holes.push_back(false);
            } else if (tag.rfind(" circle", 0) == 0) {
                Poly p;
                const float cx = Num(tag, "cx"), cy = Num(tag, "cy"), rr = Num(tag, "r");
                Arc(p, cx, cy, rr, rr, 0, 6.2831853f, std::max(16, static_cast<int>(rr * 6)));
                out.fills.push_back(p);
                out.holes.push_back(false);
            } else if (tag.rfind(" path", 0) == 0) {
                ParsePath(Attr(tag, "d"), Attr(tag, "fill-rule") == "evenodd", out);
            } else if (tag.rfind(" polyline", 0) == 0) {
                PathReader r{ nullptr };
                const std::string pts = Attr(tag, "points");
                r.s = pts.c_str();
                Poly p;
                while (r.HasNumber()) p.push_back(r.Number());
                out.strokes.push_back(p);
                out.widths.push_back(Num(tag, "stroke-width", 2));
            }
        }
        return out;
    }

    struct Cached { Parsed layer[2]; bool ready = false; };
    Cached& Get(Glyphs::Id id) {
        static Cached s_cache[static_cast<int>(Glyphs::Id::kCount)];
        Cached& c = s_cache[static_cast<int>(id)];
        if (!c.ready) { c.layer[0] = Parse(kDefs[static_cast<int>(id)].a); c.layer[1] = Parse(kDefs[static_cast<int>(id)].b); c.ready = true; }
        return c;
    }


    struct Map { const char* title; Glyphs::Id id; Theme::ToneId tone; };
    using G = Glyphs::Id;
    using T = Theme::ToneId;
    const Map kExact[] = {
        // разделы и страницы
        { "Общее", G::Gear, T::Blu }, { "Голос и слух", G::Voice, T::Vio }, { "Нейросеть", G::Ai, T::Blu }, { "Внешний вид", G::Look, T::Ros },
        { "Виджеты", G::Widgets, T::Tea }, { "Телефон", G::Phone, T::Pea }, { "Безопасность", G::Shield, T::Tea }, { "Безопасность и связь", G::Shield, T::Tea },
        { "О приложении", G::Info, T::Vio }, { "Островок", G::Island, T::Pea }, { "Круговое меню", G::Pie, T::Vio }, { "Особые клавиши", G::Keys, T::Pea }, { "Мышь поверх игры", G::Game, T::Pea }, { "Переводчик экрана", G::Translate, T::Blu },
        { "Окно нагрузки", G::Chip, T::Amb }, { "Процессы", G::Chip, T::Amb }, { "Синхронизация", G::Refresh, T::Pea }, { "ИИ и голос", G::Ai, T::Blu },
        { "Оверлей", G::Overlay, T::Vio }, { "Оверлей и островок", G::Island, T::Pea }, { "Приложение", G::Gear, T::Blu }, { "Поверх экрана", G::Overlay, T::Vio },
        { "Все инструменты поверх окон", G::Layers, T::Amb },
        // общее
        { "Обучение", G::Cap, T::Vio }, { "Язык", G::Globe, T::Blu }, { "Имя помощницы", G::Tag, T::Ros }, { "Как тебя зовут", G::User, T::Tea },
        { "Обращаться ко мне", G::Chat, T::Pea }, { "Как произносить имя вслух", G::Voice, T::Vio }, { "Запускать вместе с Windows", G::Rocket, T::Pea },
        { "Фоновый режим", G::Moon, T::Vio }, { "Запускать сразу в фоне", G::Moon, T::Blu }, { "Поисковик", G::Search, T::Tea }, { "Поиск файлов", G::Folder, T::Amb },
        { "Контроль памяти", G::Chip, T::Ros }, { "Анимировать в неактивном окне", G::Wave, T::Blu },
        // связь
        { "Связь с телефоном", G::Phone, T::Pea }, { "Телеграм-бот", G::Telegram, T::Blu }, { "Токен бота", G::Key, T::Amb }, { "Кому можно", G::User, T::Tea },
        { "Аккаунт Telegram", G::Telegram, T::Blu }, { "Вход через Telegram", G::Telegram, T::Blu }, { "Код для опасных команд", G::Shield, T::Ros },
        { "Уведомления в телеграме", G::Bell, T::Amb }, { "Пульт в телеграме", G::Sliders, T::Vio }, { "Снимки экрана", G::Camera, T::Pea },
        { "Блокировать при «Выключить»", G::Lock, T::Tea }, { "Показывать активность в Discord", G::Game, T::Vio }, { "Своё приложение Discord", G::Game, T::Blu },
        { "Показывать музыку", G::Music, T::Ros }, { "Показывать видео", G::Screen, T::Amb },
        // ИИ и голос
        { "Характер", G::Heart, T::Ros }, { "Можно материться", G::Chat, T::Amb }, { "Свои указания", G::Doc, T::Blu }, { "Что помнить обо мне", G::Pin, T::Pea },
        { "Скачать нейросеть", G::Download, T::Tea }, { "Профиль ответов", G::Sliders, T::Vio }, { "Отвечать через облако", G::Cloud, T::Blu },
        { "Адрес API", G::Link, T::Tea }, { "Ключ API", G::Key, T::Amb }, { "Модель в облаке", G::Cloud, T::Vio }, { "Проверить облако", G::Check, T::Tea },
        { "Модель распознавания", G::Wave, T::Vio }, { "Сама определять язык", G::Globe, T::Blu }, { "Голос", G::Voice, T::Vio }, { "Свой голос", G::Voice, T::Ros },
        { "Скорость речи", G::Timer, T::Tea }, { "Пауза — конец фразы", G::Clock, T::Amb }, { "Реакция на кашель и чих", G::Sound, T::Pea },
        { "Освобождать видеокарту", G::Chip, T::Amb }, { "Точный режим для учёбы и кода", G::Target, T::Ros }, { "База знаний", G::Doc, T::Tea },
        // поверх экрана
        { "Островок Ани у края экрана", G::Island, T::Pea }, { "Настроить островок", G::Sliders, T::Vio }, { "Перевод области экрана", G::Translate, T::Blu },
        { "Снимок области", G::Camera, T::Ros }, { "Сочетание", G::Keys, T::Ros }, { "Куда попадает снимок", G::Screen, T::Ros }, { "Раскладка в островке", G::Keys, T::Blu }, { "Сочетание для перевода", G::Keys, T::Vio }, { "Поиск по выделению", G::Search, T::Tea }, { "Сочетание для поиска", G::Keys, T::Tea }, { "Переводить на", G::Globe, T::Tea }, { "Как переводить", G::Ai, T::Amb },
        { "Открывать коротким нажатием", G::Target, T::Pea }, { "Чем открывать круговое меню", G::Keys, T::Blu }, { "Что в круговом меню", G::Folder, T::Tea },
        // виджеты
        { "Показывать виджеты", G::Widgets, T::Tea }, { "Вид виджетов", G::Layers, T::Vio }, { "Время", G::Clock, T::Blu }, { "Погода", G::Weather, T::Amb },
        { "Город", G::Pin, T::Pea }, { "Заметки", G::Doc, T::Tea }, { "Календарь", G::Clock, T::Ros }, { "Курсы валют", G::Refresh, T::Amb },
        { "Валюта курсов", G::Tag, T::Blu }, { "Мониторинг системы", G::Chip, T::Amb }, { "Быстрые фразы", G::Chat, T::Vio },
        // внешний вид
        { "Фон", G::Wallpaper, T::Vio }, { "Свои обои", G::Wallpaper, T::Ros }, { "Цвета по обоям", G::Look, T::Pea }, { "Затемнение обоев", G::Theme, T::Blu },
        { "Скорость анимации", G::Wave, T::Tea }, { "Только фон при бездействии", G::Moon, T::Vio }, { "Готовые варианты", G::Star, T::Amb },
        { "Внешний вид файлом", G::Doc, T::Blu }, { "Форма плашек и кнопок", G::Widgets, T::Pea }, { "Тема", G::Theme, T::Vio }, { "Любимый цвет", G::Heart, T::Ros },
        { "Цвет фона", G::Look, T::Blu }, { "Цвет анимации", G::Look, T::Tea }, { "Эффект окна", G::Overlay, T::Blu }, { "Шрифт", G::Font, T::Amb },
        { "Размер интерфейса", G::Search, T::Tea },
        // о приложении
        { "О программе", G::Info, T::Vio }, { "Версия", G::Tag, T::Blu }, { "Автообновления", G::Refresh, T::Tea }, { "Настройки по умолчанию", G::Refresh, T::Amb },
        { "Журнал", G::Doc, T::Pea }, { "Удалить программу", G::Trash, T::Ros },
        // островок
        { "Показывать островок", G::Island, T::Pea }, { "Где на экране", G::Pin, T::Ros }, { "Размер", G::Ruler, T::Tea }, { "Край экрана, точное место и глазки", G::Compass, T::Blu },
        { "Музыка", G::Music, T::Ros }, { "Текст песен", G::Lyrics, T::Vio }, { "Загрузки", G::Download, T::Tea }, { "Напоминания и таймеры", G::Bell, T::Amb },
        { "Напоминания", G::Bell, T::Amb }, { "Секундомер", G::Timer, T::Blu }, { "Фокусировка", G::Target, T::Pea }, { "Удаление файлов", G::Trash, T::Ros },
        { "Удаление", G::Trash, T::Ros }, { "Раскладка клавиатуры", G::Keys, T::Vio }, { "Раскладка", G::Keys, T::Vio }, { "Заряд", G::Battery, T::Tea },
        { "Зарядка", G::Battery, T::Tea }, { "Часы в покое", G::Clock, T::Blu }, { "Волна музыки", G::Wave, T::Ros }, { "Глазки", G::Eye, T::Pea },
        { "Показывать глазки", G::Eye, T::Pea }, { "Размер островка", G::Ruler, T::Tea }, { "Память", G::Chip, T::Ros }, { "Погода в островке", G::Weather, T::Amb },
    };
    const Map kWords[] = {
        { "Телеграм", G::Telegram, T::Blu }, { "Discord", G::Game, T::Vio }, { "голос", G::Voice, T::Vio }, { "цвет", G::Look, T::Ros },
        { "памят", G::Chip, T::Ros }, { "перевод", G::Translate, T::Blu }, { "Перевод", G::Translate, T::Blu }, { "нейросет", G::Ai, T::Blu },
        { "модел", G::Ai, T::Blu }, { "звук", G::Sound, T::Pea }, { "время", G::Clock, T::Blu }, { "окн", G::Overlay, T::Vio },
    };
}

Glyphs::Id Glyphs::ForTitle(const char* title, Tone* tone) {
    if (title) {
        for (const Map& m : kExact) if (!std::strcmp(m.title, title)) { if (tone) *tone = m.tone; return m.id; }
        for (const Map& m : kWords) if (std::strstr(title, m.title)) { if (tone) *tone = m.tone; return m.id; }
    }
    if (tone) *tone = Tone::Blu;
    return Id::Gear;
}

const Glyphs::Shape& Glyphs::Layer(Id id, int layer, float* alpha) {
    static Shape s_shapes[static_cast<int>(Id::kCount)][2];
    static bool s_ready[static_cast<int>(Id::kCount)] = {};
    const int i = std::clamp(static_cast<int>(id), 0, static_cast<int>(Id::kCount) - 1);
    if (!s_ready[i]) {
        const Cached& c = Get(id);
        for (int l = 0; l < 2; ++l) {
            Shape& sh = s_shapes[i][l];
            for (size_t f = 0; f < c.layer[l].fills.size(); ++f) if (!c.layer[l].holes[f]) sh.polys.push_back(c.layer[l].fills[f]);
            sh.strokes = c.layer[l].strokes;
            sh.widths = c.layer[l].widths;
            sh.cutout = kDefs[i].mode == 2 && l == 1;
        }
        s_ready[i] = true;
    }
    const int mode = kDefs[i].mode;
    layer = std::clamp(layer, 0, 1);
    if (alpha) *alpha = layer == 0 ? (mode == 0 ? 1.0f : 0.42f) : (mode == 0 ? 0.42f : 1.0f);
    return s_shapes[i][layer];
}

std::string Glyphs::Svg(Id id) {
    const int i = std::clamp(static_cast<int>(id), 0, static_cast<int>(Id::kCount) - 1);
    const auto fix = [](std::string s) { // линии — обводкой, а не заливкой
        for (size_t at = s.find("<polyline "); at != std::string::npos; at = s.find("<polyline ", at + 1))
            s.insert(at + 10, "fill=\"none\" stroke=\"currentColor\" stroke-linecap=\"round\" stroke-linejoin=\"round\" ");
        return s;
    };
    const int mode = kDefs[i].mode;
    const std::string a = fix(kDefs[i].a), b = fix(kDefs[i].b);
    std::string out = "<svg viewBox=\"0 0 24 24\" width=\"1em\" height=\"1em\" fill=\"currentColor\" aria-hidden=\"true\">";
    out += mode == 0 ? a : "<g opacity=\".42\">" + a + "</g>";
    out += mode == 0 ? "<g opacity=\".42\">" + b + "</g>" : mode == 2 ? "<g fill=\"var(--surface,#fff)\">" + b + "</g>" : b;
    return out + "</svg>";
}
