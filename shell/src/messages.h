/* messages.h — the §3.3 German message table, externalized in one header
 * constant file (NFR-USE-002). Layouts must tolerate ~30 % longer English
 * strings; the strings themselves are verbatim from technical-design §3.3
 * and ui-design §3.
 *
 * FEAT-002 fills the IO_* rows (codes 2–4). PST_ERR_ARG 8 still has no row at
 * all and keeps row 1's string (D-104, pinned by a contract test), so the
 * banner is never blank. The banner meta line (ui-design §3, U-008/U-011)
 * lives here too — it is message content, not layout.
 */
#ifndef PST_SHELL_MESSAGES_H
#define PST_SHELL_MESSAGES_H

#include <cstdint>
#include <string>
#include <vector>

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

inline const std::string& ioMissing() {
    static const std::string s =
        "Die Datei existiert nicht. Bitte prüfen Sie den Pfad.";
    return s;
}

inline const std::string& ioPermission() {
    static const std::string s =
        "Auf die Datei kann nicht zugegriffen werden. Bitte Berechtigungen prüfen.";
    return s;
}

inline const std::string& ioLocked() {
    static const std::string s =
        "Die Datei ist durch ein anderes Programm gesperrt. Bitte Outlook schließen und erneut versuchen.";
    return s;
}

inline const std::string& damagedWarning() {
    static const std::string s =
        "Die Datei ist teilweise beschädigt. Ein Teil der Ordnerstruktur konnte nicht gelesen werden.";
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

/* §3.4 index rows (FEAT-003), verbatim. progressText is the running strip's
 * line; U-012: an estimate of 0 has no ratio, so the bar is indeterminate and
 * the line loses its numbers. */
inline std::string progressText(uint32_t indexed, uint32_t estimate) {
    if (estimate == 0) return "Indexierung läuft";
    return "Indexierung: " + std::to_string(indexed) + " von " +
           std::to_string(estimate) + " Mails";
}

inline const std::string& indexingDone() {
    static const std::string s = "Indexierung abgeschlossen";
    return s;
}

inline const std::string& indexingAborted() {
    static const std::string s = "Indexierung abgebrochen — Teilindex verfügbar";
    return s;
}

inline const std::string& indexingFailed() {
    static const std::string s = "Indexierung fehlgeschlagen";
    return s;
}

/* The abort control's label, verbatim (ui-design §5, U-014). */
inline const std::string& cancelIndexingLabel() {
    static const std::string s = "Abbrechen";
    return s;
}

/* Banner line 1: one verbatim row per ABI error code (§3.3). PST_ERR_ARG 8
 * has no row (D-104) and keeps row 1's string. */
inline std::string bannerFor(int code) {
    switch (code) {
        case 1: return notAPst();
        case 2: return ioMissing();
        case 3: return ioPermission();
        case 4: return ioLocked();
        case 5: return unsupported();
        case 6: return encrypted();
        case 7: return badStruct();
        case 9: return internal();
        default: return notAPst(); /* 8 (PST_ERR_ARG): row-1 fallback, D-104 */
    }
}

/* Banner line 2 (ui-design §3): only where line 1 names a cause without a
 * next step — codes 1, 5, 6, 7, 9. Codes 2–4 already carry their own next
 * step in the row, so they get no meta. */
inline std::string bannerMetaFor(int code) {
    static const std::string kOtherFile =
        "Bitte eine andere .pst-Datei auswählen.";
    switch (code) {
        case 1:
        case 5:
        case 6:
        case 7:
        case 9:
            return kOtherFile;
        default:
            return std::string(); /* 2, 3, 4, 8 */
    }
}

/* Tree marker for a folder whose child reference failed to resolve (U-009). */
inline const std::string& damagedSuffix() {
    static const std::string s = "(unvollständig)";
    return s;
}

/* Status line for a damaged open (U-010). */
inline std::string readableRatio(int readable, int total) {
    return std::to_string(readable) + " von " + std::to_string(total) +
           " Ordnern lesbar";
}

/* The damaged folders, first five named, remainder counted (ui-design §3). */
inline std::string folderList(const std::vector<std::string>& names) {
    const std::size_t shown = names.size() < 5u ? names.size() : 5u;
    std::string out;
    for (std::size_t i = 0; i < shown; ++i) {
        if (i) out += ", ";
        out += names[i];
    }
    if (names.size() > shown) {
        out += " … und " + std::to_string(names.size() - shown) + " weitere";
    }
    return out;
}

/* Banner line 2 for a damaged open. U-011: when both flags are set there is
 * still exactly one banner, and its meta names both facts. */
inline std::string damageBannerMeta(bool truncated,
                                    const std::vector<std::string>& damagedNames) {
    const std::string names = folderList(damagedNames);
    if (truncated) {
        return "Der sichtbare Ausschnitt ist durch die Lesegrenze begrenzt; "
               "nicht lesbar: " + names;
    }
    return names;
}

/* Warning banner line 1 (§3.2 flags): bit 1 outranks bit 0 (U-011); bit 0
 * alone keeps FEAT-001's truncation row. */
inline std::string warningFor(bool truncated, bool damaged) {
    if (damaged) return damagedWarning();
    return truncated ? truncatedWarning() : std::string();
}

}  // namespace messages

#endif /* PST_SHELL_MESSAGES_H */
