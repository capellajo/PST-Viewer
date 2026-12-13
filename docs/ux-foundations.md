# UX-Grundlagen — PST Viewer

> Source: docs/srs.md (v0.2, EARS) · docs/architecture.md (v1-Entwurf) · docs/use-cases.md (UC-001..UC-006) · Last updated: 2026-12-13
> **Design values live in `docs/design.md` and `docs/tokens.json`** — this document references them and never restates them.
> Design-Source-Mode: **research** — kein Design-Dokument, keine Bilder in `docs/design-refs/`, kein Design-Tool verbunden. Die Richtung ist ein **Vorschlag**, noch nicht vom Product Owner bestätigt (siehe §4).

## 1. Overview

**Surfaces: genau eine.** Die Architektur kennt ein einziges UI-Container-Objekt — die UI-Shell (Qt/C++, FR-IF-UI-001) mit drei Primärregionen: Ordnerbaum, Mailliste, Mail-Detail. Die Surface ist daher **`DESK`** (Desktop-Anwendung). Der in Phase 3 als v2-Kandidat genannte macOS-Build ist **dieselbe Surface**, nicht eine neue: gleiche Screens, gleiches Token-Set, nur andere Plattform-Randbedingungen. Deshalb gibt es keine Cross-Surface-Reconciliation (Teil C entfällt).

**Designrichtung (kurz):** ruhig, präzise, nativ — flächenhafte Panels, zurückhaltende Neutralfarben, ein Blau als Accent, hohe Kontraste, minimale Motion. Der Mail-Inhalt ist das einzige Element, das "atmet". Vollständige Begründung in design.md §1; alle Werte in design.md §2 / tokens.json.

**Warum diese Richtung plausibel ist:** die SRS-Adressaten sind private Archiv-Nutzer mit geringer technischer Vorbildung (SRS §2.3, UC1), die ein Archiv *einmal* öffnen und eine Mail *finden* wollen — keine POWER-Features erwarten; NFR-USE-001 verlangt 90 % Task-Erfolg ohne Dokumentation. Native Desktop-Konventionen (Datei-Dialog, Menüleiste, Statuszeile) senken die Einstiegshürde, ohne erklärt werden zu müssen.

---

## Part A — Shared Core

### A1 Brand & visual direction
Kein Marken- oder Brand-Guideline existiert. Das Blau ist eine **funktionale** Entscheidung (Accent für Auswahl, Primär-Action, Fokus), kein Markenversprechen. Die emotionale Botschaft ist nicht "modern", sondern **verlässlich**: Das Tool zeigt ehrlich, was es lesen konnte und was nicht (FR-FILE-005, FR-ATT-005, FR-SEARCH-003). Details: design.md §1 und §6.

### A2 Voice & tone
Deutsch (FR-SET-001), kurz, konkret, immer mit nächstem Schritt. Fachbegriffe nur, wenn unvermeidbar, dann in einem Nebensatz erklärt. Say/Don't-Say-Muster stehen in design.md §6 — Screen-Texte in diesem Dokument folgen genau diesen Mustern. Alle Strings sind externalisiert (NFR-USE-002); Layouts müssen ~30 % längere englische Strings ohne Abschnitt verkraften.

### A3 Design language (Zusammenfassung — Werte nicht hier)
- Semantische **Rollen-Tokens**, nicht Rohfarben; Light- und Dark-Thema (FR-SET-002) sind dieselben Rollen mit anderen Werten, nie eine zweite Palette.
- **System-Font-Stacks** statt Web-Fonts — NFR-SEC-001 verbietet ausgehende Verbindungen; Mono nur für Rohquelle (FR-MAIL-006) und Dateinamen.
- Spacing-Raster 4/8/12/16/24/32, kleine Radien, genau zwei Ebenen (raised, overlay), Motion nur 150/250 ms und reduzierbar auf 0 ms.
- Zwei Border-Rollen: eine für Komponentenrand (≥3:1), eine rein dekorative Hairline.

### A4 Accessibility standard
Die SRS benennt **keine** formale Norm. Aus NFR-USE-001 (90 % Task-Erfolg nicht-technischer Erstanwender), FR-SET-002 (Light/Dark), FR-SET-003 (vollständige Tastaturbedienung) sowie den Empty-/Error-State-Anforderungen (FR-BROW-006, FR-SEARCH-004, FR-MAIL-007, FR-FILE-003) wird **WCAG 2.1 AA als betrieblicher Maßstab** abgeleitet — alle Text/Hintergrund-Paare sind per Skript gemessen ≥ 4.5:1 in beiden Themen, Komponentenrand ≥ 3:1 (design.md §2, §5). Diese Bar überstimmt jede andere Design-Quelle.

### A5 Querschnitt-Prinzipien
1. **Der Inhalt schlägt die Chrome** — Detailbereich hat Vorrang vor Bedienelementen.
2. **Partial ist normal** — Beschädigung und Unvollständigkeit werden lokal benannt (welcher Ordner, welcher Anhang), nie global verschleiert.
3. **Keine Schreibmöglichkeit ins PST** (FR-FILE-006) — es gibt keinen Button, der das suggeriert.
4. **Tastatur-Parität** — jede Maus-Affordanz ist per Tastatur erreichbar (FR-SET-003).
5. **Sichtbarkeit vor Eleganz** — Status, Schaden und Filterzustand sind zusätzlich zu Farbe lesbar.

---

## Part B — Surface `DESK` (Desktop)

### B1 Users & jobs (aus SRS §2.3, nicht neu erhoben)
| User class (SRS) | Rolle auf DESK | Primäre Jobs |
| :--- | :--- | :--- |
| UC1 — Privater Archiv-Nutzer (primär) | gelegentliche Nutzung, geringe technische Vorbildung, erwartet selbsterklärende UI | PST öffnen → Ordner finden → Mail lesen → Anhang speichern (UC-001, UC-002, UC-003) |
| UC2 — Technisch versierter Helfer (sekundär) | dieselbe Person mit Expertise; toleriert Komplexität | Rohquelle prüfen (FR-MAIL-006), gezielt suchen/filtern (UC-004), Export strukturieren (UC-005) |

Beide Klassen teilen denselben Screen-Set; UC2 unterscheidet sich nur durch Zusatzflüsse (Rohquelle, Filter, Export), nicht durch eigene Screens. Deshalb gibt es pro Screen nur **eine** Variante — die Sekundär-Nutzer erhalten erweiterte Funktionen in bestehenden Screens, keine eigenen Screens.

### B2 Information architecture & navigation

Drei stabile Regionen (FR-IF-UI-001): **Ordnerbaum** (Navigation), **Mailliste** (Auswahl), **Mail-Detail** (Inhalt). Die Hierarchie ist flach: es gibt nur eine Ebene "Postfach → Ordner → Mail"; die Suche ist kein eigener Navigationszweig, sondern ein Zustand der Maillisten-Region. Die Werkzeugleiste ist immer präsent; die Statuszeile ist immer präsent (Indexierungsstatus ist für das Verständnis des Inhalts entscheidend).

```mermaid
graph TD
  start["Startansicht (SCR-DESK-001)"] -->|"Öffnen-Dialog"| dialog["PST öffnen (SCR-DESK-002)"]
  start -->|"Drag & Drop (FR-IF-UI-002)"| browser["Browser-Ansicht (SCR-DESK-003)"]
  dialog -->|"erfolgreich"| browser
  dialog -->|"Abbruch"| start
  browser -->|"Ordner wählen"| list["Mailliste (Region in SCR-DESK-003)"]
  list -->|"Mail wählen"| detail["Mail-Detail (SCR-DESK-004)"]
  detail -->|"Textansicht (FR-MAIL-003)"| detail
  detail -->|"Rohquelle (FR-MAIL-006)"| raw["Rohquelle (SCR-DESK-005)"]
  detail -->|"Anhang öffnen (FR-ATT-002)"| preview["Anhang-Vorschau (SCR-DESK-006)"]
  browser -->|"Suche (FR-SEARCH-001)"| search["Suchergebnisse (SCR-DESK-007)"]
  detail -->|"Export (FR-EXP-001)"| export["Export-Dialog (SCR-DESK-008)"]
  browser -->|"Export (FR-EXP-004)"| export
  start -->|"Einstellungen (FR-SET-005)"| settings["Einstellungen (SCR-DESK-009)"]
  browser -->|"Einstellungen"| settings
  start -->|"Hilfe (FR-SET-004)"| help["Hilfe & Info (SCR-DESK-010)"]
  browser -->|"Hilfe"| help
```

### B3 Key flows

**Öffnen und browsen (UC-001)** — der kritischste Pfad, weil er die 5-Sekunden-Bar (NFR-PERF-001) und die 90 %-Task-Erfolg-Bar (NFR-USE-001) entscheidet.

```mermaid
flowchart TD
  pick["PST ausgewählt (UC-001)"] --> check["Struktur-Check (Parser-Core)"]
  check -->|"gültig"| tree["Ordnerbaum mit Mail-Zählern (FR-BROW-001)"]
  check -->|"keine gültige Struktur (FR-BROW-007)"| emptyPane["Leeransicht: Kein Postfach geöffnet"]
  check -->|"verschlüsselt (FR-FILE-004)"| encMsg["Hinweis: Verschlüsselte PSTs werden nicht unterstützt"]
  check -->|"beschädigt/abgebrochen (FR-FILE-005)"| partial["Teilansicht + Flag teilweise beschädigt"]
  check -->|"Zugriffsfehler (FR-FILE-008)"| errPane["Fehleransicht mit Ursache"]
  tree --> idx["Indexierung im Hintergrund (FR-FILE-002)"]
  idx -->|"läuft"| list["Mailliste, inkrementell (FR-BROW-004)"]
  idx -->|"Abbruch (FR-FILE-009)"| cancelled["Indexierung stopped; bereits gelesene Ordner bleiben nutzbar"]
  list -->|"leerer Ordner (FR-BROW-006)"| emptyList["Dieser Ordner enthält keine Nachrichten."]
  list -->|"Sortierung (FR-BROW-003)"| sorted["Liste neu sortiert"]
  sorted --> list
```

**Mail sicher lesen (UC-002)** — Security ist hier ein UX-Problem, weil die Fallbacks sichtbar sein müssen (NFR-SEC-003, ADR-005).

```mermaid
flowchart TD
  select["Mail ausgewählt (UC-002)"] --> head["Kopf: Sender, Empfänger, Datum, Betreff (FR-MAIL-001)"]
  head --> html{"HTML darstellbar?"}
  html -->|ja| body["Renderter HTML-Text, aktive Inhalte blockiert (FR-MAIL-002)"]
  html -->|nein (FR-MAIL-004)| plainFallback["Textansicht + Hinweis auf Renderfehler"]
  html -->|"kein lesbarer Text (FR-MAIL-007)"| noText["Diese Nachricht enthält keinen lesbaren Text."]
  body -->|"Textansicht (FR-MAIL-003)"| plain["Klartext-Ansicht"]
  body -->|"Rohquelle (FR-MAIL-006)"| raw["Monospace-Rohquelle, kopierbar"]
```

**Anhang (UC-003)**

```mermaid
flowchart TD
  chip["Anhang-Chip: Name, Typ, Größe (FR-ATT-001)"] --> kind{"Vorschau möglich?"}
  kind -->|"Bild, PDF, Text (FR-ATT-002)"| preview["Vorschau im Rahmen (SCR-DESK-006)"]
  kind -->|"nein (FR-ATT-004)"| dlOnly["Nicht als Vorschau verfügbar — nur Download"]
  kind -->|"defekt (FR-ATT-005)"| attErr["Fehler nur für diesen Anhang; Mail bleibt lesbar"]
  preview -->|"Download (FR-ATT-003)"| target["Zielort wählen → Datei geschrieben"]
  dlOnly -->|"Download (FR-ATT-003)"| target
```

**Suchen und filtern (UC-004)**

```mermaid
flowchart TD
  query["Suchbegriff eingegeben (UC-004)"] --> run{"Treffer?"}
  run -->|ja| results["Betreff, Sender, Datum, Ordner (FR-SEARCH-002)"]
  run -->|nein (FR-SEARCH-004)| noMatch["Keine Treffer für „…“. Kürzeren Suchbegriff versuchen."]
  results --> filter{"Filter (FR-SEARCH-005)"}
  filter -->|"Datumsbereich"| narrowed["Gefilterte Treffer"]
  filter -->|"mit Anhängen"| narrowed
  results --> partialIdx{"Index unvollständig (FR-SEARCH-003)?"}
  partialIdx -->|ja| banner["Dauerhafter Hinweis: unvollständiger Index"]
  partialIdx -->|nein| results
```

**Export (UC-005)** — der einzige Pfad, der Daten verändert (Schreibvorgang außerhalb des PST, NFR-SEC-002).

```mermaid
flowchart TD
  action["Export ausgelöst (UC-005)"] --> scope{"Einzel-Mail oder Ordner?"}
  scope -->|"einzelne Mail (FR-EXP-001)"| eml["EML-Datei"]
  scope -->|"Ordner (FR-EXP-002/003)"| mbox["MBOX je Ordner"]
  eml --> exists{"Ziel existiert bereits (FR-EXP-007)?"}
  mbox --> exists
  exists -->|ja| confirm["Dialog: Überschreiben oder neuen Namen verwenden"]
  exists -->|nein| write["Schreiben mit Fortschritt (FR-EXP-005)"]
  confirm --> write
  write -->|"Fehler (FR-EXP-006)"| errExport["Ursache + welche Items geschrieben wurden"]
  write -->|erfolgreich| done["Erfolgsmeldung mit Dateipfad"]
```

**Hilfe & Einstellungen (UC-006)** — bewusst kurz: keine Onboarding-Strecke (FR-SET-004), Einstellungen sind selten.

```mermaid
flowchart TD
  help["Hilfe-Menü (FR-SET-004)"] --> shortcuts["Kurze Anleitung + Tastaturübersicht"]
  settings["Einstellungen (FR-SET-006)"] --> theme{"Light oder Dark (FR-SET-002)?"}
  theme -->|umschalten| swapped["Thema sofort, gleiche Rollen, neue Werte"]
  settings --> last["Letzte PST gespeichert (FR-SET-005)"]
  last -->|"beim nächsten Start"| reopen["Öffnen anbieten (SCR-DESK-001)"]
  settings -->|"Speichern fehlgeschlagen (FR-SET-007)"| defaults["Standardwerte + Hinweis in Hilfe/Info"]
```

### B4 Screen inventory (surface `DESK`)

IDs sind stabil: **nicht umbenennen, nicht neu nummerieren, nicht wiederverwenden.** Entfernte Screens bleiben als `Removed` tombstoned.

| SCR-ID | Screen | Zweck | Realisierte FRs | Status |
| :--- | :--- | :--- | :--- | :--- |
| SCR-DESK-001 | Startansicht | Leere Shell vor dem ersten Öffnen; Drag-&-Drop-Ziel; "Letzte PST öffnen"-Angebot | FR-FILE-001, FR-IF-UI-002, FR-SET-005, FR-BROW-008 | planned |
| SCR-DESK-002 | PST-öffnen-Dialog | Dateiauswahl (system nativ), Ersetzen einer offenen PST | FR-FILE-001, FR-FILE-007 | planned |
| SCR-DESK-003 | Browser-Ansicht | Shell mit Ordnerbaum + Mailliste; Indexierungs- und Teilindex-Status | FR-BROW-001, FR-BROW-004, FR-BROW-005, FR-SEARCH-003, FR-FILE-002, FR-FILE-005 | planned |
| SCR-DESK-004 | Mail-Detail | Kopf, Body, Read-Status, Anhang-Chips, HTML/Text-Umschaltung | FR-MAIL-001, FR-MAIL-002, FR-MAIL-003, FR-MAIL-005, FR-ATT-001 | planned |
| SCR-DESK-005 | Rohquelle | Unformatierte Quellansicht, monospace, kopierbar | FR-MAIL-006 | planned |
| SCR-DESK-006 | Anhang-Vorschau | Vorschau im versunkenen Rahmen, Download-Action | FR-ATT-002, FR-ATT-003, FR-ATT-004, FR-ATT-005 | planned |
| SCR-DESK-007 | Suchergebnisse | Trefferliste mit Betreff/Sender/Datum/Ordner; Filter-Chips | FR-SEARCH-001, FR-SEARCH-002, FR-SEARCH-004, FR-SEARCH-005 | planned |
| SCR-DESK-008 | Export-Dialog | Ziel, Format, Überschreiben-Abfrage, Fortschritt | FR-EXP-001..FR-EXP-006 | planned |
| SCR-DESK-009 | Einstellungen | Thema, Sprache (v2-Ready), Standards, letzte PST | FR-SET-001, FR-SET-002, FR-SET-005, FR-SET-006 | planned |
| SCR-DESK-010 | Hilfe & Info | Kurzanleitung, Tastaturübersicht, Version, Hinweis auf fehlende Netzwerkfunktionen | FR-SET-004, FR-SET-007, NFR-SEC-001 | planned |

**Pane-Zustände** (keine eigenen Screens, aber Teil der Component-Spezifikation in design.md §4): Leerzustand, Fehlerzustand, Beschädigungsflag, Loading-Skeleton, Kompakt-Layout unter 1024 px (Baum wird Selektor), Detail-Overlay unter 800 px.

### B5 Surface-specific components

Vollständige Spezifikation mit allen Zuständen in design.md §4. Der DESK-spezifische Satz: Toolbar, Folder-Tree, Mail-Row, Mail-Detail-Card, Raw-Source-View, Attachment-Chip/Preview, Search-Field + Filter-Chips, Progress-Bar, Empty-State, Error/Warning-Banner, Dialog, Status-Bar, lokaler Icon-Set. Keine Komponente hat eine DESK-only-Abweichung vom Shared Core — es gibt nur eine Surface.

### B6 Token-Overrides

**Keine.** DESK nutzt das Shared-Core-Token-Set unverändert. Plattform-Unterschiede (Win 10+ vs. Ubuntu LTS, NFR-COMP-001/002) betreffen nur die Render-Maps (Qt-QSS vs. native Widgets), nicht die Rollenwerte.

---

## Part C — Cross-Surface reconciliation

**Entfällt:** es gibt genau eine Surface (`DESK`). Der macOS-v2-Kandidat (NFR-COMP-002) bleibt dieselbe Surface; würde er je eigenständige Screens bekommen, wäre das eine neue Surface mit eigener Inventar-Ergänzung — dann käme Teil C ins Spiel.

---

## Part D — Offene Fragen & Risiken

| # | Offen / Risiko | Warum es zählt | Vorschlag |
| :--- | :--- | :--- | :--- |
| 1 | **Designrichtung ist nicht bestätigt.** Modus *research*, keine Design-Quelle gefunden (kein design.md, keine Bilder in `docs/design-refs/`, kein Design-Tool verbunden). | Die Tokens sind eine Proposal; eine Abweichung nach der Implementierung ist teuer. | Product Owner bestätigt oder korrigiert design.md §1/§2 vor der ersten UI-Slice. |
| 2 | **Keine formale Accessibility-Norm in der SRS.** | WCAG 2.1 AA ist abgeleitet, nicht bestellt; ein Audit braucht eine benannte Bar. | In der SRS nachtragen (Amendment), oder AA explizit als Vertragsbestandteil der Acceptance-Kriterien. |
| 3 | **Detail-Overlay unter 800 px vs. NFR-PERF-004 (≤1 s Detailansicht).** Overlay-Rendering ist teurer als ein statisches Panel. | UX-Vorschlag kann eine Performance-NFR berühren. | In der Implementierungsplanung messen; Overlay nur bei <800 px aktivieren. |
| 4 | **Lokalisierung vs. Layout.** NFR-USE-002 verlangt Externalisierung; deutsche Labels sind kurz, englische ~30 % länger. | Abschnitte oder abgeschnittene Labels zerstören die 90 %-Task-Erfolg (NFR-USE-001). | Tokens `treeWidth`/`listMin` als *Minima*, nicht Fixwerte; Text-Expansions-Test in der v2-Planung. |
| 5 | **Suchergebnisse: eigener Screen oder Liste?** SCR-DESK-007 ist als Screen inventarisiert; denkbar ist ein Zustand der Mailliste. | Beeinflust Task-Slice und Test-Design. | SCR-DESK-007 beibehalten (klarere Zustandstrennung); Implementierung kann dieselbe Row-Komponente wiederverwenden. |
| 6 | **Große Archive (5 GB, ~100.000 Mails) — Statuszeilen-Text.** "1–250 von 4.312" ist lesbar, aber die virtuelle Scroll-Kante ist für UC1-Nutzer erklärungsbedürftig. | NFR-PERF-005, FR-BROW-005 | Visible Count + expliziter Hinweis beim ersten Laden eines großen Ordners. |
| 7 | **Kein Mockup-Anker.** Es gibt keine Referenzbilder; ui-design-Slices starten aus Text. | Hohe Varianz zwischen Slices. | Vor der ersten UI-Slice 2–3 Anker-Screens (003, 004, 008) als ASCII-/Wireframe-Spec festlegen. |

---

## 5. Handoffs

- **Screen-Inventar (B4)** → implementation-planning: jede FEAT-Slice referenziert SCR-IDs; RTM-Plan-Refs werden dort gesetzt (Design-Refs bleiben, sie werden nur ergänzt, nie überschrieben).
- **`docs/design.md` + `docs/tokens.json`** → jede UI-Session (ui-design, feature-implementation): Werte ändern **nur** in tokens.json, die CSS-Block-Form in design.md §2 ist abgeleitet.
- **Empfehlung:** `docs/design.md` in `CLAUDE.md` referenzieren, damit jede Coding-Agent-Session die Render-Regeln automatisch lädt (die Datei existiert noch nicht — sie entsteht in project-scaffolding bzw. beim ersten UI-Slice).
- **Nächster Pipeline-Schritt:** implementation-planning (FEAT-Slices, Reihenfolge, RTM-Plan-Refs). Design-Richtung sollte vorher bestätigt werden (offene Frage 1).
