#pragma once

#include <game/enhance/voice_language.h>
#include <runtime/kernel/ee_memory.h>

namespace rac1::online {
inline const char* local_text(const char* en, const char* fr, const char* de, const char* es, const char* it) {
    const int own = voice_session_own_language();
    switch (own >= 0 ? own : ee_read<int32_t>(0x15ed88)) {
        case 2: return fr;
        case 3: return de;
        case 4: return es;
        case 5: return it;
        default: return en;
    }
}
inline const char* locked_text() {
    return local_text("Locked", "Verrouill\x8c", "Gesperrt", "Bloqueado", "Bloccato");
}
inline const char* session_slot_text() {
    return local_text("\x10 Session   \x11 No save", "\x10 Session   \x11 Sans sauvegarde",
                      "\x10 Sitzung   \x11 Ohne Speichern", "\x10 Partida   \x11 Sin guardar",
                      "\x10 Sessione   \x11 Non salvare");
}
inline const char* recovery_text() {
    // The font's Square glyph, as on the other controller prompts.
    return local_text("\x13 Load online backup", "\x13 Charger copie en ligne", "\x13 Online-Kopie laden",
                      "\x13 Cargar copia online", "\x13 Carica copia online");
}
}  // namespace rac1::online
