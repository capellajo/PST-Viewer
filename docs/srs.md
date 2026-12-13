# Software Requirements Specification: PST Viewer

> Version: 0.2 · Status: Finalized · Last updated: 2026-12-13
> Requirement syntax: EARS

## Revision History

| Version | Date | Author | Changes |
| :------ | :--- | :----- | :------ |
| 0.1 | 2026-12-13 | Requirements Engineering | Skeleton angelegt; Phase 1 (Rahmung & Scope) gefüllt. |
| 0.2 | 2026-12-13 | Requirements Engineering | Vollständige Spezifikation: 48 funktionale FRs (7 Areas), 7 Interface-FRs, 17 NFRs; Use cases UC-001..UC-006 und RTM erstellt; TBD-001..TBD-004 gelöst; MVP-Grenze konkretisiert (Basicsuche in v1). |

## 1. Introduction
### 1.1 Purpose
Diese Software Requirements Specification (SRS) beschreibt die vollständigen funktionalen und nicht-funktionalen Anforderungen für **PST Viewer**, eine plattformübergreifende Desktop-Anwendung zum Ansehen von E-Mails in Microsoft-Outlook-Archivdateien (`.pst`). Das Dokument ist die Single Source of Truth für die nachgelagerten Phasen (Architektur, UX-Design, Implementierungsplanung, Abnahme).

### 1.2 Product vision & scope
**Problem:** E-Mail-Archive im PST-Format stammen aus Outlook Classic; viele Nutzer haben PST-Dateien, aber kein funktionierendes Outlook mehr, mit dem sie diese öffnen können. Bestehende Lösungen sind meist Windows-only, kostenpflichtig oder technisch unzugänglich.

**Vision:** Ein einfacher, sicherer und schneller Viewer, mit dem private Nutzer ihre PST-Archive ohne Outlook öffnen, durchsuchen (Ordnerstruktur) und E-Mails samt Anhängen lesen können — vollständig lokal, ohne Internetzwang.

**In Scope (v1):**
- Öffnen und Einlesen lokaler PST-Dateien
- Darstellung der Ordnerstruktur (Ordnerbaum) und Auflistung der E-Mails pro Ordner
- Lesen einer E-Mail: Absender, Empfänger, Datum, Betreff, Text-/HTML-Rumpf
- Anzeige und Download von Anhängen (Vorschau für Bilder/PDF/Text)
- Basicsuche (Betreff, Absender, Datum) über die indizierten E-Mails
- Export von E-Mails/Ordnern in EML- und MBOX-Format
- Grundeinstellungen der Anwendung

**Out of Scope (v1):**
- Bearbeiten, Löschen oder Schreiben von E-Mails in der PST (Read-only)
- Synchronisation mit Mail-Servern oder Cloud-Konten
- Kalender, Kontakte, Aufgaben aus PST-Dateien
- Volltextsuche über Mail-Inhalte (Kandidat für v2 — TBD-001 durch Basicsuche in v1 teilgelöst)

**MVP-Grenze:** Das MVP (v1) umfasst die in Scope genannten Funktionen einschließlich der Basicsuche über Betreff und Absender (TBD-001 gelöst). Nicht im MVP: Volltextsuche über Mail-Inhalte, ANSI-PST/OST-Dateien, macOS-Unterstützung, Mehrfachauswahl-Export.

### 1.3 Goals & success metrics
- **G1 — Zugänglichkeit ohne Outlook:** Nutzer können eine typische PST-Datei ohne Installierung von Outlook öffnen und E-Mails lesen. (Messgröße: 100 % der getesteten Standard-PST-Dateien öffnen ohne Fehler.)
- **G2 — Einfache Bedienung:** Ein technisch unerfahrener Nutzer findet eine gesuchte E-Mail innerhalb weniger Minuten. (Messgröße: Task-Erfolgsrate ≥ 90 % in Usability-Tests ohne Dokumentation.)
- **G3 — Vertrauenswürdigkeit:** Keine Nutzerdaten oder E-Mail-Inhalte verlassen den Rechner. (Messgröße: 0 ausgehende Netzwerkverbindungen außer optionaler Hilfe/Update-Prüfung.)

### 1.4 Definitions, acronyms & abbreviations
Siehe Glossary (Appendix A). Kurz: **PST** = Outlook Personal Storage Table (proprietäres Dateiformat); **EML** = Einzelnachrichten-Format (RFC 822); **MBOX** = MAILBOX-Containerformat; **OST** = Outlook Offline Storage Table.

### 1.5 References
- Microsoft Open Specifications: [MS-PST] — Outlook PST file format specification
- ISO/IEC/IEEE 29148 — SRS-Struktur dieser Spezifikation

## 2. Overall Description
### 2.1 Product perspective
PST Viewer ist ein eigenständiges lokales Desktop-Programm (kein Teil von Outlook, keine Server-Anbindung). Systemgrenze: Die Anwendung liest PST-Dateien vom lokalen Dateisystem, stellt Inhalte dar und schreibt Export-Dateien (EML/MBOX) auf das lokale Dateisystem. Externe Akteure: das Betriebssystem (Dateisystem), der Nutzer; optional der Browser für Help-Dokumente.

### 2.2 Product functions (summary)
1. Dateiöffnung & PST-Einlesung
2. Ordner-/Mail-Browsing
3. E-Mail-Ansicht (Detaildarstellung)
4. Anhang-Handling
5. Export (EML/MBOX)
6. Basicsuche und Filter über indizierte Mails (Volltextsuche: v2-Kandidat)
7. Einstellungen & Hilfe

### 2.3 User classes & characteristics
- **UC1 — Privater Archiv-Nutzer (primär):** Einzelne Personen mit alten Outlook-Backups; gelegentliche Nutzung; geringe technische Vorkenntnisse; erwarten selbsterklärende Bedienung und deutsche Oberfläche.
- **UC2 — Technisch versierter Helfer (sekundär):** Familienmitglieder/IT-affine Personen, die Archive für andere durchsehen; tolerieren mehr Komplexität, erwarten zuverlässige Dateianalyse.

### 2.4 Operating environment
- Plattformen (garantiert in v1): Windows 10+, aktuelle Ubuntu-LTS-Version (Desktop). macOS ist nicht Teil der v1-Akzeptanzmatrix (v2-Kandidat) — bewusst eingegrenzte Abweichung zur frühen "cross-platform"-Formulierung.
- Betrieb vollständig lokal; keine Internetverbindung erforderlich.
- Dateigrößen: unterstützte PST-Dateien bis 5 GB (obere Grenze gemäß NFR-PERF-001).

### 2.5 Constraints
- Das PST-Format ist proprietär; Struktur ist nur durch die öffentliche [MS-PST]-Spezifikation dokumentiert — die Implementierung muss auf dieser Basis arbeiten.
- E-Mail-Inhalte sind besonders sensible personenbezogene Daten (DSGVO-Relevanz): Verarbeitung ausschließlich lokal.
- Keine Abhängigkeit von installiertem Outlook oder Microsoft-Bibliotheken.

### 2.6 Assumptions & dependencies
- PST-Dateien sind unverschlüsselt und lokal lesbar (verschlüsselte PST: TBD-003).
- Dateien stammen überwiegend aus Outlook 2010+ (Unicode-PST); ältere ANSI-PST werden nach Möglichkeit unterstützt (TBD-002 zu OST/älteren Formaten).
- Der Nutzer hat Lesezugriff auf die Datei; ausreichender Speicherplatz für Exporte ist vorhanden.

## 3. Specific Requirements
### 3.1 Functional requirements

#### 3.1.1 Dateiöffnung & PST-Einlesung
| ID | Requirement | Priority | Status | Notes / rules |
| :-- | :---------- | :------- | :----- | :------------ |
| FR-FILE-001 | When the user selects a PST file (via file dialog or drag & drop), the system shall begin loading the file and display the folder structure. | Must | Active | Timing governed by NFR-PERF-001. |
| FR-FILE-002 | While a PST file is being indexed in the background, the system shall show indexing progress and make already-read folders available for viewing. | Must | Active | |
| FR-FILE-003 | If the selected file is not a PST file or is structurally unreadable, then the system shall display a plain-language error message and abort loading without crashing. | Must | Active | Error text in the UI language. |
| FR-FILE-004 | If the PST file is encrypted or password-protected, then the system shall display a message stating that this file type is not supported. | Should | Active | Resolves TBD-003: no decryption in v1. |
| FR-FILE-005 | If the PST file is truncated or partially corrupted, then the system shall read the recoverable portion, display it, and flag the file as partially damaged. | Should | Active | Best-effort recovery. |
| FR-FILE-006 | The system shall never write to or modify an opened PST file. | Must | Active | Strict read-only; genuine ubiquitous requirement. |
| FR-FILE-007 | When the user opens a new PST file while one is already open, the system shall close the current file and open the new one. | Must | Active | Only one file open at a time. |
| FR-FILE-008 | If the selected file cannot be accessed (missing, permission denied, locked by another process), then the system shall display an error naming the cause. | Must | Active | |
| FR-FILE-009 | When the user cancels an ongoing load, the system shall stop indexing and release all resources held for that file. | Should | Active | |

#### 3.1.2 Ordner- & Mail-Browsing
| ID | Requirement | Priority | Status | Notes / rules |
| :-- | :---------- | :------- | :----- | :------------ |
| FR-BROW-001 | When a PST file is successfully loaded, the system shall display the folder tree including nested folders and the mail count per folder. | Must | Active | |
| FR-BROW-002 | When the user selects a folder, the system shall display a list of that folder's mails showing sender, subject, date, read status, and an attachment indicator. | Must | Active | |
| FR-BROW-003 | When the user changes the sort criterion, the system shall sort the mail list by date, sender, or subject, ascending or descending. | Must | Active | |
| FR-BROW-004 | While background indexing is running, the system shall incrementally update mail lists and folder counts as more mails are read. | Must | Active | |
| FR-BROW-005 | While a folder contains more than 100 mails, the system shall load the mail list incrementally (pagination or virtualized scrolling). | Must | Active | Pagination required on every large list. |
| FR-BROW-006 | If a folder contains no mails, then the system shall display an empty-state message instead of a blank area. | Must | Active | |
| FR-BROW-007 | If the PST file contains no valid folder structure, then the system shall display an appropriate empty/error state. | Must | Active | |
| FR-BROW-008 | When the current file is closed or replaced, the system shall clear the folder tree and mail lists. | Should | Active | |

#### 3.1.3 E-Mail-Ansicht (Detaildarstellung)
| ID | Requirement | Priority | Status | Notes / rules |
| :-- | :---------- | :------- | :----- | :------------ |
| FR-MAIL-001 | When the user selects a mail from a list, the system shall display sender, recipient(s), date/time, subject, and body. | Must | Active | |
| FR-MAIL-002 | When a mail body is HTML, the system shall render it formatted while blocking active content (scripts, remote resource loading). | Must | Active | Security: no script execution, no remote fetches. |
| FR-MAIL-003 | When the user requests the plain-text view of a mail, the system shall display the body as plain text. | Must | Active | Toggle per decision in Phase 2 round B. |
| FR-MAIL-004 | If an HTML body cannot be rendered, then the system shall fall back to a plain-text display and note the fallback. | Must | Active | |
| FR-MAIL-005 | When a mail is displayed, the system shall show its read status and the number of attachments. | Must | Active | |
| FR-MAIL-006 | Where the user requests the raw source of a mail, the system shall display the unrendered message source. | Should | Active | Power-user feature for UC2. |
| FR-MAIL-007 | If a mail has no readable body, then the system shall display a notice instead of an empty view. | Must | Active | |

#### 3.1.4 Anhang-Handling
| ID | Requirement | Priority | Status | Notes / rules |
| :-- | :---------- | :------- | :----- | :------------ |
| FR-ATT-001 | When a mail is opened, the system shall list all its attachments with name, file type, and size. | Must | Active | |
| FR-ATT-002 | When the user selects an image, PDF, or plain-text attachment, the system shall show a preview inside the viewer. | Must | Active | Previews rendered from the PST stream, not written to the PST. |
| FR-ATT-003 | When the user downloads an attachment, the system shall save it to a user-chosen location without modifying the PST file. | Must | Active | Enforces FR-FILE-006. |
| FR-ATT-004 | If an attachment type cannot be previewed, then the system shall offer download-only for that attachment. | Must | Active | |
| FR-ATT-005 | If an attachment is corrupt or unreadable, then the system shall display an error for that attachment while keeping the mail view usable. | Must | Active | |

#### 3.1.5 Suche
| ID | Requirement | Priority | Status | Notes / rules |
| :-- | :---------- | :------- | :----- | :------------ |
| FR-SEARCH-001 | When the user enters a search query, the system shall search the subject and sender of all indexed mails. | Must | Active | Full-text search over bodies is a v2 candidate. |
| FR-SEARCH-002 | When search results are displayed, the system shall show subject, sender, date, and containing folder for each match. | Must | Active | |
| FR-SEARCH-003 | While background indexing is still running, the system shall search only over indexed mails and indicate how complete the index is. | Must | Active | |
| FR-SEARCH-004 | If no mail matches the search query, then the system shall display an empty-state message rather than an empty list. | Must | Active | |
| FR-SEARCH-005 | When the user applies a filter (date range or has-attachments) to a folder, the system shall limit the mail list to the filtered mails. | Should | Active | Basic filtering in v1; advanced filters v2. |

#### 3.1.6 Export (EML/MBOX)
| ID | Requirement | Priority | Status | Notes / rules |
| :-- | :---------- | :------- | :----- | :------------ |
| FR-EXP-001 | When the user exports a selected mail, the system shall save it as a single .eml file at a user-chosen location. | Must | Active | |
| FR-EXP-002 | When the user exports a folder, the system shall save all mails of that folder as one .mbox file. | Must | Active | |
| FR-EXP-003 | When the user exports the entire archive, the system shall create one .mbox file per folder. | Must | Active | |
| FR-EXP-004 | When a mail is exported, the system shall preserve its headers, body, and attachments in the exported file. | Must | Active | |
| FR-EXP-005 | While a bulk export (folder or archive) is running, the system shall display export progress. | Should | Active | |
| FR-EXP-006 | If an export fails (disk full, invalid path, permission denied), then the system shall display an error naming the cause and report which items were already written. | Must | Active | |
| FR-EXP-007 | If the target export file already exists, then the system shall ask the user before overwriting or generate a unique file name. | Should | Active | |

#### 3.1.7 Einstellungen & Hilfe
| ID | Requirement | Priority | Status | Notes / rules |
| :-- | :---------- | :------- | :----- | :------------ |
| FR-SET-001 | The system shall provide its user interface in German (v1; English localization in v2). | Must | Active | Localization readiness as NFR-COMP requirement. |
| FR-SET-002 | When the user toggles the appearance, the system shall switch between light and dark mode. | Should | Active | |
| FR-SET-003 | The system shall support keyboard navigation for its core operations (select folder, select mail, open mail detail, trigger export). | Should | Active | |
| FR-SET-004 | When the user opens the help menu item, the system shall display short instructions for opening a file, browsing folders, reading mails, and exporting. | Must | Active | No separate onboarding in v1. |
| FR-SET-005 | The system shall remember the most recently opened PST file and offer reopening it on next launch. | Should | Active | |
| FR-SET-006 | The system shall persist user settings (e.g., appearance) across sessions. | Should | Active | |
| FR-SET-007 | If settings cannot be saved, then the system shall continue with defaults and note this in the help/about view. | Should | Active | |

### 3.2 External interface requirements

#### 3.2.1 User interfaces (requirements level)
| ID | Requirement | Priority | Status | Notes |
| :-- | :---------- | :------- | :----- | :---- |
| FR-IF-UI-001 | The system shall present a desktop graphical interface with three primary regions: folder tree, mail list, and mail detail view. | Must | Active | Layout/visual design is owned by UX, not here. |
| FR-IF-UI-002 | The system shall accept PST files via an open-file dialog and via drag & drop onto the application window. | Must | Active | |

#### 3.2.2 Hardware interfaces
| ID | Requirement | Priority | Status | Notes |
| :-- | :---------- | :------- | :----- | :---- |
| FR-IF-HW-001 | The system shall run on standard desktop hardware without specialized devices; sufficient local disk space is required for export operations. | Must | Active | |

#### 3.2.3 Software / third-party interfaces
| ID | Requirement | Priority | Status | Notes |
| :-- | :---------- | :------- | :----- | :---- |
| FR-IF-SW-001 | The system shall read PST files solely via the local file system and shall not depend on any installed Outlook or Microsoft component. | Must | Active | Parser implementation follows the [MS-PST] specification. |
| FR-IF-SW-002 | The system shall write exported files (EML/MBOX) to user-selected locations on the local file system using standard file-system APIs. | Must | Active | |
| FR-IF-SW-003 | Where a preview of an image/PDF/text attachment is shown, the system shall render it using built-in or bundled rendering capability, not an external application. | Should | Active | |

#### 3.2.4 Communication interfaces
| ID | Requirement | Priority | Status | Notes |
| :-- | :---------- | :------- | :----- | :---- |
| FR-IF-COM-001 | The system shall have no communication interfaces to servers or networks in v1 (fully local operation). | Must | Active | Reinforces NFR-SEC-001. |

### 3.3 Non-functional requirements

#### Performance
| ID | Requirement | Priority | Status | Notes |
| :-- | :---------- | :------- | :----- | :---- |
| NFR-PERF-001 | For a PST file up to 5 GB, the system shall display the first folder view within 5 seconds of file selection. | Must | Active | Resolves TBD-004: 5 GB supported ceiling. |
| NFR-PERF-002 | The system shall complete background indexing at a rate of no more than 1 minute per GB of file size. | Must | Active | |
| NFR-PERF-003 | Background indexing shall use no more than 1 GB of additional RAM beyond the application baseline. | Must | Active | |
| NFR-PERF-004 | Opening an indexed mail's detail view shall take no more than 1 second. | Should | Active | |
| NFR-PERF-005 | A search over an index of up to 100,000 mails shall return results within 2 seconds. | Should | Active | |

#### Security & privacy
| ID | Requirement | Priority | Status | Notes |
| :-- | :---------- | :------- | :----- | :---- |
| NFR-SEC-001 | The system shall make no outgoing network connections during normal operation; optional help/update links are opened only on explicit user action. | Must | Active | |
| NFR-SEC-002 | Mail contents and attachment data shall never leave the user's machine except when the user explicitly exports files to a chosen location. | Must | Active | |
| NFR-SEC-003 | Content read from a PST file (HTML, attachment data) shall never be executed as code. | Must | Active | Complements FR-MAIL-002. |
| NFR-SEC-004 | The system shall collect no telemetry or usage statistics. | Must | Active | GDPR-relevant, local-only processing. |

#### Reliability & availability
| ID | Requirement | Priority | Status | Notes |
| :-- | :---------- | :------- | :----- | :---- |
| NFR-REL-001 | The application shall run fully offline with all features available. | Must | Active | |
| NFR-REL-002 | Malformed, corrupted, or truncated PST files shall never crash the application; the app shall degrade to a clear error or partial view. | Must | Active | Tested with deliberately damaged fixtures. |
| NFR-REL-003 | Error conditions shall be recorded in a local log file to support troubleshooting. | Should | Active | |

#### Usability & localization
| ID | Requirement | Priority | Status | Notes |
| :-- | :---------- | :------- | :----- | :---- |
| NFR-USE-001 | First-time users without technical background shall complete the core tasks (open a PST, find and read a mail) with a task success rate of at least 90 % within 10 minutes, without external documentation. | Must | Active | Mirrors goal G2. |
| NFR-USE-002 | All UI text shall be externalized so that an English localization can be added in v2 without code changes. | Should | Active | v1 ships German only (FR-SET-001). |

#### Compatibility
| ID | Requirement | Priority | Status | Notes |
| :-- | :---------- | :------- | :----- | :---- |
| NFR-COMP-001 | The application shall be guaranteed to run on Windows 10+ and the current Ubuntu LTS release. | Must | Active | macOS is a v2 candidate, not part of the v1 acceptance matrix. |
| NFR-COMP-002 | The application shall run on systems without Outlook installed. | Must | Active | |

#### Maintainability
| ID | Requirement | Priority | Status | Notes |
| :-- | :---------- | :------- | :----- | :---- |
| NFR-MNT-001 | The PST-parsing core shall be covered by automated unit tests to at least 80 %. | Should | Active | |

### 3.4 Other requirements
- Project management: v1 delivery scope is defined by the Must requirements; Should requirements may slip to v2 if v1 schedule pressure arises (decided during implementation planning).

## Appendix A — Glossary
| Begriff | Bedeutung |
| :------ | :-------- |
| PST | Outlook "Personal Storage Table", proprietäres Containerformat für E-Mail-Archive |
| Unicode-PST | PST-Format ab Outlook 2010 (UTF-16); Gegensatz: ANSI-PST (ältere Versionen) |
| OST | Offline Storage Table — synchronisierter Cache eines Exchange-Kontos |
| EML | Eine einzelne E-Mail als RFC-822-Datei |
| MBOX | Textbasiertes Archivformat für viele E-Mails (pro Ordner eine Datei) |

## Appendix B — Open questions / TBD
- **TBD-001:** *(gelöst)* Basicsuche (Betreff, Absender, Datum) ist in v1 enthalten (FR-SEARCH-001..005); Volltextsuche über Mail-Inhalte ist v2-Kandidat.
- **TBD-002:** *(gelöst)* v1 unterstützt nur Unicode-PST (Outlook 2010+); ANSI-PST und OST-Dateien sind nicht in Scope.
- **TBD-003:** *(gelöst)* Verschlüsselte/geschützte PST-Dateien werden nicht entschlüsselt; der Viewer zeigt eine Unsupported-Meldung (FR-FILE-004).
- **TBD-004:** *(gelöst)* Obere Grenze der unterstützten Dateigröße: 5 GB, messbar verankert in NFR-PERF-001.
