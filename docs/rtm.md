# Requirements Traceability Matrix — PST Viewer

> Source: docs/srs.md (v0.2, EARS) · docs/use-cases.md · Last updated: 2026-12-13
> Columns downstream-owned (Design ref, Plan ref, Test ref) are **appended**, never overwritten.
> `Design ref` = detailed-design / architecture artifact; `Plan ref` = FEAT-NNN from the implementation plan;
> `Test ref` = acceptance/verification report. Verification state is computed from these columns — it is never stored separately.

## Functional requirements — Dateiöffnung & PST-Einlesung

| Req ID | Requirement (short) | Priority | Status | Source | Use case(s) | Design ref | Plan ref | Test ref |
| :----- | :------------------ | :------- | :----- | :----- | :----------- | :--------- | :------- | :------- |
| FR-FILE-001 | PST-Datei auswählen → Laden beginnt, Ordnerstruktur wird gezeigt | Must | Active | Stakeholderinterview (Phase 1/2) | UC-001 | ADR-002, features/FEAT-001-pst-open/technical-design.md, features/FEAT-001-pst-open/ui-design.md | FEAT-001 | _TBD_ |
| FR-FILE-002 | Indexierung im Hintergrund mit Fortschrittsanzeige, Ordner sofort sichtbar | Must | Active | Stakeholderinterview (Phase 2) | UC-001 | ADR-004 | FEAT-003 | FEAT-003 local run 2026-12-20 (re-run at HEAD): index_worker.rs `the_tree_is_in_the_store_at_the_first_poll` + e2e_journey.cpp `midIndexPaintsAPartialInfoStrip` on the 200 000-record `bulk.pst` fixture (a partial bar is unobservable on the smaller fixtures — see tasks.md T7); CI/Windows deferred (DEF-001) |
| FR-FILE-003 | Keine/strukturell unlesbare PST → klare Fehlermeldung, kein Crash | Must | Active | Stakeholderinterview (Phase 2) | UC-001 | ADR-002, features/FEAT-001-pst-open/technical-design.md, features/FEAT-001-pst-open/ui-design.md | FEAT-001 | _TBD_ |
| FR-FILE-004 | Verschlüsselte/passwortgeschützte PST → Unsupported-Meldung | Should | Active | Stakeholderinterview (TBD-003) | UC-001 | ADR-002, features/FEAT-002-open-error-paths/technical-design.md, features/FEAT-002-open-error-paths/ui-design.md | FEAT-002 | _TBD_ |
| FR-FILE-005 | Truncierte/beschädigte PST → recoverbarer Teil wird gezeigt und markiert | Should | Active | Stakeholderinterview (Phase 2) | UC-001 | ADR-002, features/FEAT-002-open-error-paths/technical-design.md, features/FEAT-002-open-error-paths/ui-design.md | FEAT-002 | _TBD_ |
| FR-FILE-006 | Geöffnete PST wird nie geschrieben oder verändert | Must | Active | Goal G3 / Read-only-Entscheidung | UC-001, UC-003, UC-005 | ADR-002, features/FEAT-001-pst-open/technical-design.md, features/FEAT-001-pst-open/ui-design.md | FEAT-001 | _TBD_ |
| FR-FILE-007 | Neue Datei geöffnet → aktuelle Datei wird geschlossen (nur eine PST offen) | Must | Active | Stakeholderinterview (Phase 2) | UC-001 | ADR-004 | FEAT-003 | FEAT-003 local run 2026-12-20 (re-run at HEAD): open/mod.rs handle registry (`open_close_never_leaves_two_live_handles`) + test_open_controller.cpp `swapFunnelClearsModelBeforeNewTree` + e2e_journey.cpp `swapClearsModelBeforeNewTree` |
| FR-FILE-008 | Datei nicht zugreifbar → Fehlermeldung mit Ursache | Must | Active | Stakeholderinterview (Phase 2) | UC-001 | ADR-002, features/FEAT-002-open-error-paths/technical-design.md, features/FEAT-002-open-error-paths/ui-design.md | FEAT-002 | _TBD_ |
| FR-FILE-009 | Laden abbrechen → Indexierung stoppen, Ressourcen freigeben | Should | Active | Stakeholderinterview (Phase 2) | UC-001 | ADR-004 | FEAT-003 | FEAT-003 local run 2026-12-20 (re-run at HEAD): index_worker.rs `abort_between_chunks_freezes_progress_and_keeps_committed_rows` + `cancelling_through_the_handle_freezes_progress_at_the_store_state` + e2e_journey.cpp `abortButtonFreezesStripAndWarns` + test_open_controller.cpp `cancelButtonIsKeyboardReachableAndAborts` (keyboard route: tab-order reachability and a Space press drive `aborted=1`, added 2026-12-20); the fd-release half of the criterion is proven only by the reopen path (DEF-002), and the first abort test failed once in 30 load-stressed runs (DEF-003) |

## Functional requirements — Ordner- & Mail-Browsing

| Req ID | Requirement (short) | Priority | Status | Source | Use case(s) | Design ref | Plan ref | Test ref |
| :----- | :------------------ | :------- | :----- | :----- | :----------- | :--------- | :------- | :------- |
| FR-BROW-001 | Ordnerbaum mit verschachtelten Ordnern und Mailzählern | Must | Active | Stakeholderinterview (Phase 1) | UC-001 | ADR-003, features/FEAT-001-pst-open/technical-design.md, features/FEAT-001-pst-open/ui-design.md | FEAT-001 | _TBD_ |
| FR-BROW-002 | Mailliste: Absender, Betreff, Datum, Lesestatus, Anhang-Indikator | Must | Active | Stakeholderinterview (Phase 1) | UC-001, UC-004 | ADR-003 | FEAT-004 | _TBD_ |
| FR-BROW-003 | Sortierung nach Datum/Absender/Betreff, auf- oder absteigend | Must | Active | Stakeholderinterview (Phase 2) | UC-001 | ADR-003 | FEAT-004 | _TBD_ |
| FR-BROW-004 | Listen und Zähler wachsen während der Indexierung sichtbar | Must | Active | Stakeholderinterview (Phase 2) | UC-001 | ADR-003, ADR-004 | FEAT-003 | FEAT-003 local run 2026-12-20 (re-run at HEAD): index_worker.rs `progress_counts_only_increase` + test_open_controller.cpp `snapshotPatchesCountsInPlaceWithoutRebuild` + e2e_journey.cpp `midIndexPaintsAPartialInfoStrip` |
| FR-BROW-005 | Ordner > 100 Mails → schrittweises Nachladen | Must | Active | Stakeholderinterview (Phase 2) | UC-001 | ADR-003 | FEAT-004 | _TBD_ |
| FR-BROW-006 | Leerer Ordner → Empty-State-Meldung statt leerer Fläche | Must | Active | Stakeholderinterview (Phase 2) | UC-001 | _TBD_ | FEAT-004 | _TBD_ |
| FR-BROW-007 | Keine gültige Ordnerstruktur → Empty-/Fehlerzustand | Must | Active | Stakeholderinterview (Phase 2) | UC-001 | features/FEAT-002-open-error-paths/technical-design.md, features/FEAT-002-open-error-paths/ui-design.md | FEAT-002 | _TBD_ |
| FR-BROW-008 | Datei geschlossen/ersetzt → Baum und Listen geleert | Should | Active | Stakeholderinterview (Phase 2) | UC-001 | ADR-004 | FEAT-003 | FEAT-003 local run 2026-12-20 (re-run at HEAD): folder_store.rs `purge_cascades_to_mails_and_spares_the_other_key` + e2e_journey.cpp `swapClearsModelBeforeNewTree` (the E2E proves the ordered clear-then-load sequence; the zero-row interval itself is pinned by `test_open_controller.cpp` `swapFunnelClearsModelBeforeNewTree` recording row counts `[old, 0, new]` — see tasks.md T7) |

## Functional requirements — E-Mail-Ansicht

| Req ID | Requirement (short) | Priority | Status | Source | Use case(s) | Design ref | Plan ref | Test ref |
| :----- | :------------------ | :------- | :----- | :----- | :----------- | :--------- | :------- | :------- |
| FR-MAIL-001 | Detailansicht: Absender, Empfänger, Datum/Uhrzeit, Betreff, Rumpf | Must | Active | Stakeholderinterview (Phase 1) | UC-002, UC-004 | _TBD_ | FEAT-005 | _TBD_ |
| FR-MAIL-002 | HTML-Rumpf formatiert, aktive Inhalte blockiert | Must | Active | Stakeholderinterview (Phase 2, Round B) | UC-002 | ADR-005 | FEAT-006 | _TBD_ |
| FR-MAIL-003 | Plaintext-Toggle zeigt Rumpf als Klartext | Must | Active | Stakeholderinterview (Phase 2, Round B) | UC-002 | _TBD_ | FEAT-007 | _TBD_ |
| FR-MAIL-004 | HTML nicht renderbar → Plaintext-Fallback mit Hinweis | Must | Active | Stakeholderinterview (Phase 2) | UC-002 | ADR-005 | FEAT-006 | _TBD_ |
| FR-MAIL-005 | Lesestatus und Anzahl der Anhänge werden angezeigt | Must | Active | Stakeholderinterview (Phase 2) | UC-002 | _TBD_ | FEAT-005 | _TBD_ |
| FR-MAIL-006 | Rohquelle der Mail anzeigen (Power-User) | Should | Active | User class UC2 (technisch versiert) | UC-002 | _TBD_ | FEAT-008 | _TBD_ |
| FR-MAIL-007 | Kein lesbarer Rumpf → Hinweis statt leerer Ansicht | Must | Active | Stakeholderinterview (Phase 2) | UC-002 | _TBD_ | FEAT-007 | _TBD_ |

## Functional requirements — Anhang-Handling

| Req ID | Requirement (short) | Priority | Status | Source | Use case(s) | Design ref | Plan ref | Test ref |
| :----- | :------------------ | :------- | :----- | :----- | :----------- | :--------- | :------- | :------- |
| FR-ATT-001 | Anhänge mit Name, Dateityp und Größe auflisten | Must | Active | Stakeholderinterview (Phase 1) | UC-003 | _TBD_ | FEAT-009 | _TBD_ |
| FR-ATT-002 | Vorschau für Bild/PDF/Text im Viewer | Must | Active | Stakeholderinterview (Phase 2, Round B) | UC-003 | _TBD_ | FEAT-010 | _TBD_ |
| FR-ATT-003 | Download an gewähltes Ziel, PST bleibt unverändert | Must | Active | Stakeholderinterview (Phase 2, Round B) | UC-003 | _TBD_ | FEAT-009 | _TBD_ |
| FR-ATT-004 | Nicht vorschau-barer Typ → nur Download | Must | Active | Stakeholderinterview (Phase 2) | UC-003 | _TBD_ | FEAT-010 | _TBD_ |
| FR-ATT-005 | Beschädigter Anhang → Fehler nur für diesen Anhang, Mail bleibt nutzbar | Must | Active | Stakeholderinterview (Phase 2) | UC-003 | _TBD_ | FEAT-010 | _TBD_ |

## Functional requirements — Suche

| Req ID | Requirement (short) | Priority | Status | Source | Use case(s) | Design ref | Plan ref | Test ref |
| :----- | :------------------ | :------- | :----- | :----- | :----------- | :--------- | :------- | :------- |
| FR-SEARCH-001 | Basicsuche über Betreff und Absender aller indizierten Mails | Must | Active | Stakeholderinterview (TBD-001 gelöst) | UC-004 | ADR-003 | FEAT-011 | _TBD_ |
| FR-SEARCH-002 | Treffer mit Betreff, Absender, Datum, Ordner | Must | Active | Stakeholderinterview (Phase 2) | UC-004 | ADR-003 | FEAT-011 | _TBD_ |
| FR-SEARCH-003 | Suche nur über indizierte Mails + Vollständigkeitsangabe | Must | Active | Stakeholderinterview (Phase 2) | UC-004 | ADR-003, ADR-004 | FEAT-011 | _TBD_ |
| FR-SEARCH-004 | Kein Treffer → Empty-State-Meldung | Must | Active | Stakeholderinterview (Phase 2) | UC-004 | _TBD_ | FEAT-011 | _TBD_ |
| FR-SEARCH-005 | Filter Datumsbereich / "hat Anhänge" auf Ordner | Should | Active | Stakeholderinterview (Phase 2) | UC-004 | ADR-003 | FEAT-012 | _TBD_ |

## Functional requirements — Export

| Req ID | Requirement (short) | Priority | Status | Source | Use case(s) | Design ref | Plan ref | Test ref |
| :----- | :------------------ | :------- | :----- | :----- | :----------- | :--------- | :------- | :------- |
| FR-EXP-001 | Einzelmail → .eml am gewählten Ziel | Must | Active | Stakeholderinterview (Phase 1, Round C) | UC-005 | _TBD_ | FEAT-013 | _TBD_ |
| FR-EXP-002 | Ordner → eine .mbox-Datei | Must | Active | Stakeholderinterview (Phase 1, Round C) | UC-005 | _TBD_ | FEAT-014 | _TBD_ |
| FR-EXP-003 | Ganzes Archiv → .mbox pro Ordner | Must | Active | Stakeholderinterview (Phase 1, Round C) | UC-005 | _TBD_ | FEAT-014 | _TBD_ |
| FR-EXP-004 | Export enthält Header, Rumpf und Anhänge | Must | Active | Stakeholderinterview (Phase 2) | UC-005 | _TBD_ | FEAT-013 | _TBD_ |
| FR-EXP-005 | Massenexport zeigt Fortschritt | Should | Active | Stakeholderinterview (Phase 2) | UC-005 | _TBD_ | FEAT-015 | _TBD_ |
| FR-EXP-006 | Exportfehler → Ursache + bereits geschriebene Items melden | Must | Active | Stakeholderinterview (Phase 2) | UC-005 | _TBD_ | FEAT-015 | _TBD_ |
| FR-EXP-007 | Zieldatei existiert → Rückfrage oder eindeutiger Name | Should | Active | Stakeholderinterview (Phase 2) | UC-005 | _TBD_ | FEAT-015 | _TBD_ |

## Functional requirements — Einstellungen & Hilfe

| Req ID | Requirement (short) | Priority | Status | Source | Use case(s) | Design ref | Plan ref | Test ref |
| :----- | :------------------ | :------- | :----- | :----- | :----------- | :--------- | :------- | :------- |
| FR-SET-001 | Deutschsprachige Oberfläche in v1 (EN in v2) | Must | Active | Stakeholderinterview (Round C) | UC-006 | _TBD_ | FEAT-016 | _TBD_ |
| FR-SET-002 | Light-/Dark-Mode umschaltbar | Should | Active | Stakeholderinterview (Round C) | UC-006 | _TBD_ | FEAT-016 | _TBD_ |
| FR-SET-003 | Tastatur-Navigation für Kernoperationen | Should | Active | Stakeholderinterview (Round C) | UC-002, UC-006 | _TBD_ | FEAT-016 | _TBD_ |
| FR-SET-004 | Hilfe-Menüpunkt mit Kurzanleitung | Must | Active | Stakeholderinterview (Round C) | UC-006 | _TBD_ | FEAT-017 | _TBD_ |
| FR-SET-005 | Zuletzt geöffnete PST wird zum Wiederöffnen angeboten | Should | Active | Stakeholderinterview (Phase 2) | UC-006 | _TBD_ | FEAT-018 | _TBD_ |
| FR-SET-006 | Einstellungen sessionsübergreifend persistent | Should | Active | Stakeholderinterview (Phase 2) | UC-006 | _TBD_ | FEAT-016 | _TBD_ |
| FR-SET-007 | Einstellungen nicht speicherbar → Defaults + Hinweis | Should | Active | Stakeholderinterview (Phase 2) | UC-006 | _TBD_ | FEAT-017 | _TBD_ |

## External interface requirements

| Req ID | Requirement (short) | Priority | Status | Source | Use case(s) | Design ref | Plan ref | Test ref |
| :----- | :------------------ | :------- | :----- | :----- | :----------- | :--------- | :------- | :------- |
| FR-IF-UI-001 | Desktop-GUI mit drei Regionen: Baum, Liste, Detail | Must | Active | Phase 4 (Interfaces) | UC-001, UC-002, UC-006 | ADR-006, features/FEAT-001-pst-open/technical-design.md, features/FEAT-001-pst-open/ui-design.md | FEAT-001 | _TBD_ |
| FR-IF-UI-002 | Dateiwahl per Dialog und Drag & Drop | Must | Active | Phase 4 (Interfaces) | UC-001 | ADR-006, features/FEAT-001-pst-open/technical-design.md, features/FEAT-001-pst-open/ui-design.md | FEAT-001 | _TBD_ |
| FR-IF-HW-001 | Standard-Desktop-Hardware; lokaler Speicher für Exporte | Must | Active | Phase 4 (Interfaces) | UC-005 | _TBD_ | Foundations | _TBD_ |
| FR-IF-SW-001 | PST-Lesung nur über lokales Dateisystem, ohne Outlook | Must | Active | Phase 4 (Interfaces), [MS-PST] | UC-001 | ADR-002, features/FEAT-001-pst-open/technical-design.md, features/FEAT-001-pst-open/ui-design.md | FEAT-001 | _TBD_ |
| FR-IF-SW-002 | Export schreibt EML/MBOX über Standard-Filesystem-APIs | Must | Active | Phase 4 (Interfaces) | UC-003, UC-005 | _TBD_ | FEAT-013 | _TBD_ |
| FR-IF-SW-003 | Anhang-Vorschau durch eingebaute/gebündelte Renderfähigkeit | Should | Active | Phase 4 (Interfaces) | UC-002, UC-003 | ADR-005 | FEAT-010 | _TBD_ |
| FR-IF-COM-001 | Keine Netzwerk-/Server-Kommunikation in v1 | Must | Active | Phase 4 (Interfaces), Goal G3 | UC-006 | ADR-001, ADR-007 | Foundations | _TBD_ |

## Non-functional requirements

| Req ID | Requirement (short) | Priority | Status | Source | Use case(s) | Design ref | Plan ref | Test ref |
| :----- | :------------------ | :------- | :----- | :----- | :----------- | :--------- | :------- | :------- |
| NFR-PERF-001 | Erste Ordneransicht ≤ 5 s bei PST bis 5 GB | Must | Active | Goal G1, TBD-004 | UC-001 | ADR-002, ADR-003, ADR-004, features/FEAT-001-pst-open/technical-design.md | FEAT-001 | _TBD_ |
| NFR-PERF-002 | Indexierung ≤ 1 min pro GB | Must | Active | Goal G1 | UC-001 | ADR-002, ADR-004 | FEAT-003 | FEAT-003 perf-measurement.md (local, re-measured at HEAD on 2026-12-20, 6 clean reps): 1.02 GiB indexed in 0.239–0.240 s; 2 000 chunk commits in 0.514–0.712 s (five reps 0.514–0.535 s, one outlier 0.712 s). CI-target runs pending (DEF-001) |
| NFR-PERF-003 | Indexierung ≤ 1 GB zusätzlicher RAM | Must | Active | Goal G1 | UC-001 | ADR-003, ADR-004, ADR-005 | FEAT-003 | FEAT-003 perf-measurement.md (local, re-measured at HEAD on 2026-12-20, 6 clean reps): 5.15–7.35 MB extra peak RSS while indexing huge.pst (6 reps each, local, 2026-12-20); bodies never read (records.rs). CI-target runs pending (DEF-001) |
| NFR-PERF-004 | Detailansicht einer indizierten Mail ≤ 1 s | Should | Active | Goal G1 | UC-002 | ADR-003 | FEAT-005 | _TBD_ |
| NFR-PERF-005 | Suche über ≤ 100.000 Mails ≤ 2 s | Should | Active | Goal G1 | UC-004 | ADR-003 | FEAT-011 | _TBD_ |
| NFR-SEC-001 | Keine ausgehenden Netzwerkverbindungen im Normalbetrieb | Must | Active | Goal G3 | UC-006 | ADR-001, ADR-005, ADR-007 | Foundations | _TBD_ |
| NFR-SEC-002 | Mail-/Anhangdaten verlassen den Rechner nur bei explizitem Export | Must | Active | Goal G3 | UC-003, UC-005 | ADR-001 | FEAT-009 | _TBD_ |
| NFR-SEC-003 | Inhalte aus der PST werden nie als Code ausgeführt | Must | Active | Goal G3, [MS-PST] | UC-002, UC-003 | ADR-005 | FEAT-006 | _TBD_ |
| NFR-SEC-004 | Keine Telemetrie, keine Nutzungsstatistiken | Must | Active | Goal G3 | UC-005 | ADR-001 | Foundations | _TBD_ |
| NFR-REL-001 | Vollständig offline nutzbar | Must | Active | Goal G3 | — | ADR-001, ADR-007 | Foundations | _TBD_ |
| NFR-REL-002 | Beschädigte PST führen nie zu Crash, sondern zu klarer Teil-/Fehleransicht | Must | Active | Phase 3 (Reliability) | UC-001 | ADR-002, ADR-008, features/FEAT-002-open-error-paths/technical-design.md, features/FEAT-002-open-error-paths/ui-design.md | FEAT-002 | _TBD_ |
| NFR-REL-003 | Fehler werden in lokales Log geschrieben | Should | Active | Phase 3 (Reliability) | UC-006 | ADR-001 | FEAT-017 | _TBD_ |
| NFR-USE-001 | ≥ 90 % Task-Erfolg bei Erstnutzung innerhalb 10 min | Must | Active | Goal G2 | UC-001, UC-004, UC-006 | _TBD_ | Foundations | _TBD_ |
| NFR-USE-002 | UI-Texte externalisiert (EN in v2 ohne Codeänderung) | Should | Active | Phase 3 (Usability) | UC-006 | ADR-006 | FEAT-016 | _TBD_ |
| NFR-COMP-001 | Garantiert auf Windows 10+ und aktuellem Ubuntu LTS | Must | Active | Phase 3 (Compatibility) | — | ADR-001, ADR-006, ADR-007 | Foundations | _TBD_ |
| NFR-COMP-002 | Läuft ohne installiertes Outlook | Must | Active | Goal G1 | UC-001 | ADR-002, features/FEAT-001-pst-open/technical-design.md | FEAT-001 | _TBD_ |
| NFR-MNT-001 | PST-Parsing-Core ≥ 80 % Unit-Test-Abdeckung | Should | Active | Phase 3 (Maintainability) | — | ADR-002, ADR-008 | Foundations | _TBD_ |

## Coverage

- **72 requirements total:** 48 functional FRs, 7 interface FRs, 17 NFRs — every ID from `docs/srs.md` has exactly one row.
- **6 use cases (UC-001..UC-006)** cover all 55 FRs; 3 NFRs (NFR-REL-001, NFR-COMP-001, NFR-MNT-001) are system-wide properties exercised by test/design rather than a single use case.
- Design ref, Plan ref and Test ref are filled by `software-architecture` / `detailed-design`, `implementation-planning` and `acceptance-verification` respectively. A requirement counts as verified only when its Test ref points to an accepted report.
