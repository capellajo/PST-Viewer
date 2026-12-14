/* messages.h — the §3.2 German message table, externalized in one header
 * constant file (NFR-USE-002). Layouts must tolerate ~30 % longer English
 * strings; the strings themselves are verbatim from technical-design §3.2
 * and ui-design §3.
 *
 * Rows that §3.2 leaves to FEAT-002 (IO_* codes 2–4 and PST_ERR_ARG 8, which
 * has no row at all) render row 1's string, so the banner is never blank
 * (ui-design §3: "PST_ERR_ARG ... renders row 1's string").
 */
#ifndef PST_SHELL_MESSAGES_H
#define PST_SHELL_MESSAGES_H

#include <string>

namespace messages {

inline const std::string& notAPst() {
    static const std::string s =
        "Die Datei ist keine Outlook-PST-Datei. Bitte eine .pst-Datei auswählen.";
    return s;
}

inline const std::string& badStruct() {
    static const std::string s =
        "Die Ordnerstruktur der Datei ist nicht lesbar.";
    return s;
}

inline const std::string& unsupported() {
    static const std::string s =
        "Dieses Dateiformat wird nicht unterstützt (nur Unicode-PST).";
    return s;
}

inline const std::string& encrypted() {
    static const std::string s =
        "Die Datei ist verschlüsselt oder passwortgeschützt.";
    return s;
}

inline const std::string& internal() {
    static const std::string s =
        "Die Datei konnte nicht gelesen werden. Versuch erneut oder andere Datei wählen.";
    return s;
}

inline const std::string& truncatedWarning() {
    static const std::string s =
        "Die Ordnerstruktur konnte nicht vollständig gelesen werden. Ein Teil der Ordner wird angezeigt.";
    return s;
}

inline const std::string& emptyTree() {
    static const std::string s = "Kein Postfach geöffnet";
    return s;
}

inline const std::string& noFolders() {
    static const std::string s = "Keine Ordner gefunden";
    return s;
}

inline const std::string& opening() {
    static const std::string s = "Postfach wird geöffnet";
    return s;
}

inline const std::string& indexingPending() {
    static const std::string s = "Indexierung: noch nicht gestartet";
    return s;
}

/* Banner text for an ABI error code (§3.2 table; unmapped codes fall back to
 * row 1 until FEAT-002 fills rows 2–7). */
inline std::string bannerFor(int code) {
    switch (code) {
        case 1: return notAPst();
        case 5: return unsupported();
        case 6: return encrypted();
        case 7: return badStruct();
        case 9: return internal();
        default: return notAPst(); /* 2, 3, 4, 8: no verbatim row yet */
    }
}

/* Truncation warning (§3.2 rule: flags bit 0), shown alongside the tree. */
inline std::string warningFor(bool truncated) {
    return truncated ? truncatedWarning() : std::string();
}

}  // namespace messages

#endif /* PST_SHELL_MESSAGES_H */
