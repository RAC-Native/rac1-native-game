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
inline const char* session_slot_text(bool decline) {
    if (decline) return local_text("\x11 No saving", "\x11 Sans sauvegarde", "\x11 Ohne Speichern",
                                   "\x11 Sin guardar", "\x11 Non salvare");
    return local_text("\x10 Session slot", "\x10 Session", "\x10 Sitzung", "\x10 Partida", "\x10 Sessione");
}
inline const char* recovery_text() {
    // The font's Square glyph, as on the other controller prompts.
    return local_text("\x13 Load online backup", "\x13 Charger copie en ligne", "\x13 Online-Kopie laden",
                      "\x13 Cargar copia online", "\x13 Carica copia online");
}
}  // namespace rac1::online
