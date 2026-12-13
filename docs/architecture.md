# Software-Architektur — PST Viewer

> Source of truth: `docs/srs.md` (v0.2, EARS) · `docs/use-cases.md` (UC-001..UC-006) · `docs/rtm.md`
> Last updated: 2026-12-13 · Status: v1-Entwurf (Phase 1–6 der Requirements abgeschlossen)

---

## 1. Introduction & Goals

PST Viewer ist eine lokale Desktop-Anwendung, die Microsoft-Outlook-PST-Dateien
read-only öffnet, durchsuchbar macht und Mails sowie Anhänge sicher darstellt.
Die Architektur leitet sich aus den Qualitätsattributen des SRS ab — nicht aus
Technologiepräferenzen.

**Priorität der Qualitätsattribute (aus SRS §3.3):**

1. **Performance** — NFR-PERF-001..005 (5-GB-Archiv: erste Ordneransicht ≤ 5 s,
   Indexierung ≤ 1 min/GB, ≤ 1 GB Zusatz-RAM, Detailansicht ≤ 1 s, Suche ≤ 2 s
   bei 100.000 Mails)
2. **Security** — NFR-SEC-001..004 (keine ausgehenden Verbindungen, Daten
   verlassen den Rechner nur durch expliziten Export/Download, PST-Inhalt wird
   niemals als Code ausgeführt, keine Telemetrie)
3. **Robustness** — NFR-REL-001..003 (voll offline-fähig, keine Abstürze bei
   defekten PSTs, lokales Log)
4. **Compatibility** — NFR-COMP-001..002 (Windows 10+ und Ubuntu LTS, ohne
   installiertes Outlook)

**Architektur-Prinzip:** Kein Component existiert, dessen Dasein nicht durch
eines dieser Attribute oder eine FR begründet ist.

---

## 2. Constraints

| Constraint | Quelle |Architektonische Folge |
| :--- | :--- | :--- |
| MS-PST-Spezifikation ist die einzige Referenz; keine Microsoft-Bibliotheken, kein Outlook | SRS §2.5, FR-IF-SW-001, NFR-COMP-002 | Parser muss eigenständig implementiert und getestet werden |
| Keine ausgehenden Netzwerkverbindungen im Normalbetrieb | NFR-SEC-001, FR-IF-COM-001 | Keine Cloud-Store-Option, kein Auto-Update |
| Read-only-Zugriff auf PST | FR-FILE-006, NFR-SEC-002 | Jede Schreiboperation ist auf Export/Download/Index beschränkt |
| Einzelplatz, lokal, kein Server | SRS §1.2/§2.1 | Kein Auth, keine Multi-User-Konsistenz |
| Verteilung als Installer/portable Binaries | Nutzerentscheidung (Phase 2) | Kein Update-Service, Plattform-spezifische Build-Pipelines |

---

## 3. Context & Scope

PST Viewer agiert vollständig auf dem lokalen Rechner des Nutzers. Das System
hat genau einen primären Akteur (Nutzer) und eine Umgebung (Dateisystem).
Externe Systeme sind ausschließlich Dateisystem und — in v2 — der Betriebssystem-Bildschirm-/Druckerverbund.

```mermaid
flowchart LR
    user(["Nutzer"])
    subgraph host["Lokaler Rechner (Windows 10+ / Ubuntu LTS)"]
        app["PST Viewer (Desktop-App, ein Prozess)"]
        pst[("PST-Datei(en) lokal")]
        idx[("Index-DB (SQLite) + Log-Datei im App-Datenverzeichnis")]
    end
    user -->|"Datei öffnen, browsen, lesen, exportieren"| app
    app -->|"liest read-only"| pst
    app -->|"schreibt nur Index, Log, Exporte/Downloads"| idx
```

**Grenzen des Scope (explizit nicht Teil der Architektur):**

- Mail-Versand, Formatkonvertierung (PST → andere proprietäre Formate), Cloud-Sync
- Plugin-/Erweiterungssystem (v1 hat keine FR dafür)
- macOS-Unterstützung (v2-Kandidat, siehe ADR-007)
- Volltextsuche über Mail-Röpfe (v1: Betreff/Absender; FTS5 in v2, siehe ADR-003)

---

## 4. Solution Strategy

Die acht tragenden Entscheidungen, jeweils als ADR dokumentiert (§9):

1. **Modularer Monolith in einem Prozess** — eine Desktop-App braucht keine
   Netzgrenzen; Modularität ersetzt Service-Grenzen (ADR-001).
2. **Eigener MS-PST-Parser in Rust** — Kontrolle über Recovery, Speicher
   und Caching; libpst nur als Referenzdokumentation (ADR-002).
3. **Embedded SQLite als Index** — Metadaten indiziert, Röpfe on-demand aus der
   PST gelesen; erfüllt die RAM- und Latenz-NFRs (ADR-003).
4. **In-process Async-Indexing-Worker mit Abbruch** — Indexierung blockiert die
   UI nicht, FR-FILE-009 (Abbruch) ist direkt implementierbar (ADR-004).
5. **Whitelist-Sanitizer + Qt Rich Text statt WebEngine** — aktive Inhalte
   werden strukturell unmöglich, nicht nur verboten (ADR-005).
6. **Rust-Core ↔ Qt-UI über schlanke C-ABI** — zwei Sprachwelten, eine kleine
   testbare Bindungsfläche (ADR-006).
7. **Installer + portable Binaries, kein Auto-Update** — reduziert
   Angriffsfläche und Betriebskomplexität (ADR-007).
8. **Parser-Kern ≥ 80 % Coverage als CI-Gate + dünner E2E-Suite** — ROBUST-
   Nachweis über Fixture-Korpus statt manueller Tests (ADR-008).

---

## 5. Building Block View

### 5.1 Container / Module

```mermaid
flowchart TB
    subgraph app["PST Viewer — ein Prozess, modularer Monolith"]
        ui["UI-Shell (Qt / C++)"]
        binding["Binding-Layer (schlanke C-ABI)"]
        parser["Parser-Core (Rust, MS-PST)"]
        worker["Indexing-Worker (Rust, in-process async)"]
        index["Index & Search (SQLite via rusqlite)"]
        render["Render & Sanitizer (Rust + Qt Rich Text)"]
        export["Export (Rust, EML/MBOX)"]
        settings["Settings & Logging"]
    end
    pst[("PST-Datei lokal, read-only")]
    fs[("Lokales Dateisystem: Exporte, Downloads, App-Daten")]
    user(["Nutzer"]) --> ui
    ui --> binding
    binding --> parser
    binding --> index
    binding --> render
    binding --> export
    binding --> settings
    worker --> parser
    worker --> index
    parser --> pst
    export --> fs
    settings --> fs
```

### 5.2 Module und ihre Verantwortung

| Module | Verantwortung | Treibende Requirements |
| :--- | :--- | :--- |
| **UI-Shell** (Qt/C++) | Fenster, Ordnerbaum, Mailliste, Detailansicht, Suche, Export-Dialog, Settings; Tastatur- und Mausbedienung | FR-IF-UI-001, FR-IF-UI-002, FR-BROW-001..008, FR-SET-001..006, NFR-USE-001/002 |
| **Binding-Layer** | Minimale C-ABI zwischen Qt und Rust; keine Geschäftslogik hier | NFR-COMP-001, ADR-006 |
| **Parser-Core** (Rust) | PST-Struktur verifizieren, Ordnerbaum extrahieren, Mail-Metadaten und -Röpfe lesen, Anhänge extrahieren, damaged-file-Recovery | FR-FILE-001..009, FR-ATT-001..005, NFR-PERF-002/003, NFR-REL-002, NFR-MNT-001 |
| **Indexing-Worker** (Rust) | background Indexierung in Chunks, Abbruch, Fortschrittsmeldung | FR-FILE-002, 007, 009, FR-BROW-004, FR-SEARCH-003, NFR-PERF-001/002 |
| **Index & Search** | SQLite-Schema, Schreib-Leseschicht, Suche über Betreff/Absender, Ordnerfilter | FR-BROW-001..005, FR-SEARCH-001..005, NFR-PERF-004/005 |
| **Render & Sanitizer** | HTML-Whitelist-Sanitization, Plaintext-Fallback, Rohquelle, Vorschau von Anhängen | FR-MAIL-002..007, FR-ATT-003/004, FR-IF-SW-003, NFR-SEC-003 |
| **Export** | EML-Einzelnachricht, MBOX pro Ordner/Archiv, Kollisionsbehandlung, Teilerfolgsbericht | FR-EXP-001..007, NFR-SEC-002/004, FR-IF-SW-002 |
| **Settings & Logging** | Persistente Einstellungen, letzte PST, lokales Log, Fehlermeldungen | FR-SET-001..007, FR-IF-COM-001, NFR-REL-003, NFR-SEC-001/004 |

### 5.3 Datenfluss

Der Kernfluss ist bewusst **streamend und chunked**: die PST wird nie vollständig
in den Arbeitsspeicher geladen. Der Parser liest die Struktur (Header, Ordner,
NPTR-Ketten), der Worker extrahiert Metadaten in Chunks und schreibt sie in die
Index-DB; Mail-Röpfe und Anhänge werden erst bei Bedarf aus der Datei gelesen.
Damit bleibt der RAM-Verbrauch unabhängig von der Dateigröße (NFR-PERF-003) und
die erste Ordneransicht verfügbar, bevor die Indexierung abgeschlossen ist
(NFR-PERF-001).

Modul-Grenzen dienen der Robustheit: ein Fehler im Parser, in der Render- oder
Export-Schicht wird an der Modulgrenze abgefangen und in eine verständliche
Fehlermeldung übersetzt, ohne dass die App oder andere Module betroffen sind
(NFR-REL-002, UC-001/003/005 Exception-Flows).

---

## 6. Runtime View

### 6.1 UC-001 — PST öffnen und Ordnerstruktur browsen

```mermaid
sequenceDiagram
    participant U as Nutzer
    participant UI as UI-Shell (Qt)
    participant P as Parser-Core (Rust)
    participant W as Indexing-Worker
    participant DB as Index (SQLite)

    U->>UI: PST-Datei wählen (Dialog oder Drag & Drop)
    UI->>P: Struktur verifizieren
    alt keine / unlesbare PST
        P-->>UI: Fehler (FR-FILE-003)
        UI-->>U: verständliche Fehlermeldung, App bleibt stabil
    else verschlüsselt / passwortgeschützt
        P-->>UI: Unsupported (FR-FILE-004)
        UI-->>U: Hinweis "nicht unterstützt"
    else trunciert / teils beschädigt
        P-->>UI: recoverbarer Teil + Flag "teilweise beschädigt" (FR-FILE-005)
        UI-->>U: Ordnerbaum mit Warnhinweis
    end
    P-->>UI: Ordnerbaum sofort sichtbar
    UI->>W: Indexierung starten (async)
    loop pro Chunk
        W->>P: Metadaten lesen
        W->>DB: Index-Einträge schreiben
        DB-->>UI: Zähler und Listen wachsen
    end
    U->>UI: Ordner wählen, Sortierung setzen
    UI->>DB: Query (sortiert, paginiert > 100 Mails)
    DB-->>UI: Mailliste
    UI-->>U: Absender, Betreff, Datum, Lesestatus, Anhang-Indikator
    U->>UI: Laden abbrechen (optional)
    UI->>W: Abbruch signalisieren
    W->>P: Ressourcen freigeben (FR-FILE-009)
```

### 6.2 UC-002 — E-Mail sicher lesen

```mermaid
sequenceDiagram
    participant U as Nutzer
    participant UI as UI-Shell (Qt)
    participant DB as Index (SQLite)
    participant P as Parser-Core
    participant S as Sanitizer

    U->>UI: Mail auswählen
    UI->>DB: Metadaten + Lesestatus
    UI->>P: Rumpf aus PST lesen (on demand)
    P-->>S: HTML-Rumpf
    S->>S: Whitelist-Filter: Skripte, iframes, Remote-Ressourcen entfernt
    S-->>UI: sichere Rich-Text-Darstellung
    UI-->>U: Detailansicht; Lesestatus gesetzt (FR-MAIL-005)
    alt Rumpf nicht renderbar
        S-->>UI: Plaintext-Fallback mit Hinweis (FR-MAIL-004)
    else kein lesbarer Rumpf
        UI-->>U: Hinweis statt leerer Ansicht (FR-MAIL-007)
    end
    opt Rohquelle (technisch versierter Nutzer)
        U->>UI: Rohquelle anfordern (FR-MAIL-006)
        UI->>P: Original-Message-Quelltext
        UI-->>U: nicht gerendert
    end
```

### 6.3 UC-004 — Suche und Filter

Die Suche läuft als SQLite-Query über die indexierten Metadaten (Betreff,
Absender, Ordner, Datum, Anhanganzahl). Ist der Index unvollständig, wird der
Vollständigkeitsstand angezeigt (FR-SEARCH-003) — die Architektur erlaubt das,
weil Indexierung und Suche entkoppelt sind: die Worker-Schicht schreibt, die
Search-Schicht liest, unabhängig von der jeweiligen Vollständigkeit.

---

## 7. Deployment View

Es gibt keinen Server. Deployment bedeutet: plattform-spezifische Build-Artefakte
werden vom Nutzer installiert.

```mermaid
flowchart LR
    dev["Dev-Builds (Rust core + Qt UI)"]
    win["Windows: EXE / MSI"]
    lin["Ubuntu LTS: .deb + AppImage"]
    mac["macOS: v2-Kandidat"]
    user(["Nutzer-Rechner"])
    store[("PST-Dateien, App-Daten (Index, Log)")]
    dev --> win
    dev --> lin
    dev -.-> mac
    win --> user
    lin --> user
    user --> store
```

- Qt wird als Teil des Binaries gebündelt; es wird nichts zur Laufzeit heruntergeladen.
- Index-DB und Log-Datei liegen im plattformüblichen App-Datenverzeichnis.
- Beim Wechsel der PST oder beim Beenden werden Index und Temporärdaten
  kontrolliert aufgeräumt (FR-BROW-008, FR-SET-005).
- Kein Auto-Update, keine Telemetrie (NFR-SEC-001/004).

---

## 8. Cross-cutting Concepts

### 8.1 Security durch Weglassen

Die Sicherheitsarchitektur basiert nicht auf Filtern, sondern auf dem Fehlen
von Fähigkeiten:

- **Kein HTML-Rendering-Engine mit Script-Unterstützung.** Der Sanitizer
  entfernt vor der Darstellung alles, was Aktivität ermöglichen würde
  (Script-Tags, iframes,Event-Attribute, Remote-URLs). NFR-SEC-003 ist damit
  strukturell erfüllt, nicht per Convention.
- **Keine Netzwerk-Schicht.** Es gibt keine Client-Instanz, die connecten
  könnte; FR-IF-COM-001 (externe Links nur auf explizite Nutzeraktion) ist die
  einzige ausgehende Action, und sie delegiert an den Betriebssystem-Browser.
- **Single Write Path.** Schreibende Dateizugriffe existieren nur im Export-
  und Download-Modul. Jede andere Modulgruppe hat keine Schreib-API auf das
  Dateisystem. Das macht NFR-SEC-002 auditierbar: Daten verlassen den Rechner
  genau dort, wo der Nutzer es ausdrücklich tut.

### 8.2 Robustheit durch Isolation und Fixture-Korpus

Defekte PST-Dateien sind der Haupt-Robustheitsfall (UC-001 Exception-Flows
3a-3d). Der Parser-Core ist so gebaut, dass strukturelle Fehler als
**Ergebniswert** (teilweise lesbar, unsupported, fehlerhaft) zurückkehren —
nicht als Exception, die die UI-Shell erreicht. Das Fixture-Korpus
(intakt, trunciert, verschlüsselt, exotische Kodierungen) ist der Nachweis
für NFR-REL-002 und gleichzeitig die Basis der Coverage-Anforderung
(NFR-MNT-001).

### 8.3 Performance durch Streaming, Index und Paginierung

- PST wird strukturell zuerst gelesen, dann chunked indexiert (FR-FILE-002).
- Röpfe und Anhänge werden nicht dupliziert, sondern on-demand aus der Datei
  gelesen (RAM-Kapazität bleibt unabhängig von der Dateigröße).
- Maillisten werden in Chunks > 100 Mails nachgeladen (FR-BROW-005).
- Suche trifft indizierte Metadaten statt Dateivolltext (NFR-PERF-005).

### 8.4 Observability

Es gibt keine Monitoring-Infrastruktur. NFR-REL-003 verlangt ein lokales Log:
strukturierte Fehler- und Ereigniseinträge im App-Datenverzeichnis, mit
hinreichender Detailtiefe, damit ein Nutzer einen Fehler reproduzieren kann.
Keine Telemetrie, kein Reporting (NFR-SEC-004).

### 8.5 Teststrategie (siehe ADR-008)

Der Parser-Core ist der einzige Teil des Systems, dessen Korrektheit nicht
visuell prüfbar ist — deshalb konzentriert sich die harte Coverage-Gate dort.

---

## 9. Architecture Decision Records

### ADR-001 — Modularer Monolith in einem Prozess

- **Status:** akzeptiert
- **Date:** 2026-12-13
- **Requirements addressed:** FR-IF-COM-001; NFR-SEC-001, NFR-SEC-004,
  NFR-REL-001, NFR-COMP-001; UC-001..UC-006
- **Context:** PST Viewer ist eine Einzelplatz-Desktop-Anwendung ohne Server,
  ohne Multi-User und ohne ausgehende Verbindungen. Die Frage ist, ob
  Funktionseinheiten als getrennte Prozesse oder Dienste gebaut werden.
- **Decision:** Ein Prozess, modularer Monolith: klar getrennte Module mit
  definierten inneren Grenzen, aber keine Prozess- oder Netzwerkgrenzen.
- **Options considered:**
  - *Microservices* — verworfen: erfordert Infrastruktur, IPC/Netzwerk und
    widerspricht NFR-SEC-001 direkt.
  - *Plugin-/Erweiterungsarchitektur* — verworfen: v1 hat keine FR für
    Erweiterbarkeit; eine Extension-API wäre Spekulationsarchitektur.
  - *Modularer Monolith* — gewählt: Modultrennung liefert Testbarkeit und
    Fehlerisolation ohne die Komplexität verteilter Systeme.
- **Consequences:** Einfachere Build- und Debugging-Kette, keine
  Versionsinkonsistenzen zwischen Teilen; dafür muss Disziplin die Modulgrenzen
  erhalten (keine Quer-Abhängigkeiten), da es keine harten Grenzen gibt.

### ADR-002 — Eigener MS-PST-Parser in Rust

- **Status:** akzeptiert
- **Date:** 2026-12-13
- **Requirements addressed:** FR-FILE-001, 003, 004, 005, 006, 008;
  FR-IF-SW-001; NFR-PERF-002, NFR-PERF-003, NFR-REL-002, NFR-MNT-001;
  UC-001 (Exception-Flows 3a-3d)
- **Context:** MS-PST ist ein proprietäres, dokumentiertes Format. Constraint
  aus SRS §2.5: keine Microsoft-Bibliotheken, kein Outlook. Bestehende
  Open-Source-Parser (libpst, libpsts) existieren, sind aber C-Bibliotheken mit
  eigener Speicher- und Recovery-Logik.
- **Decision:** Der Parser-Core wird in Rust eigenständig implementiert; libpst
  dient ausschließlich als Referenzdokumentation für Formatdetails.
- **Options considered:**
  - *libpst/libpsts wrappen* — verworfen: keine Kontrolle über Recovery-
    Verhalten (FR-FILE-005), unklare RAM-Bounds, zusätzliche Sprachgrenze.
  - *Eigenimplementierung* — gewählt: direkter Einfluss auf Streaming,
    Caching und damaged-file-Handling; Rust gibt Ownership-Kontrolle.
- **Consequences:** Höherer Initialaufwand und Reverse-Engineering-Risiko
  (siehe §11); mitigiert durch das Fixture-Korpus und die Coverage-Gate
  (NFR-MNT-001, ADR-008). Formatabweichungen einzelner Outlook-Versionen sind
  ein dauerhaftes Pflegerisiko.

### ADR-003 — Embedded SQLite als Index

- **Status:** akzeptiert
- **Date:** 2026-12-13
- **Requirements addressed:** FR-BROW-001, 002, 003, 005; FR-SEARCH-001, 002,
  003, 005; NFR-PERF-003, NFR-PERF-004, NFR-PERF-005
- **Context:** Bis zu 100.000 Mails müssen schnell durchsucht, sortiert und
  paginiert werden, bei maximal 1 GB Zusatz-RAM und ohne externen Dienst.
- **Decision:** SQLite (rusqlite), embedded, im App-Datenverzeichnis. Die Index-
  DB enthält nur Metadaten (Betreff, Absender, Datum, Lesestatus, Anhanganzahl,
  Ordner, Body-Offset) — keine Mail-Röpfe.
- **Options considered:**
  - *Rein in-memory Index* — verworfen: 1-GB-RAM-Grenze (NFR-PERF-003) bei
    großen Archiven; kein Fortschrittspersistenz.
  - *Externe DB (Postgres)* — verworfen: widerspricht Offline- und
    Single-File-Anforderung.
  - *SQLite mit FTS5-Volltext* — zurückgestellt auf v2: v1-Suche ist
    Betreff/Absender (TBD-001: Basicsuche in v1).
- **Consequences:** Metadaten-basierte Suche ist schnell und speicherarm;
  Ropf-Suche erfordert später einen zusätzlichen Index-Aufbau. Index-DB muss
  beim Dateiwechsel geleert und konsistent gehalten werden (FR-BROW-008).

### ADR-004 — In-process Async-Indexing-Worker mit Abbruch

- **Status:** akzeptiert
- **Date:** 2026-12-13
- **Requirements addressed:** FR-FILE-002, 007, 009; FR-BROW-004, 008;
  FR-SEARCH-003; NFR-PERF-001, NFR-PERF-002
- **Context:** Die Indexierung einer 5-GB-PST dauert Minuten. Der Nutzer soll
  die Ordnerstruktur sofort sehen, Listen während der Indexierung wachsen lassen
  und den Vorgang abbrechen können (FR-FILE-009).
- **Decision:** Ein in-process Worker (Rust, async Tasks) indexiert chunked und
  reagiert auf ein Abbruch-Signal; beim Abbruch werden alle Ressourcen der
  Datei freigegeben.
- **Options considered:**
  - *Separater Indexer-Prozess* — verworfen: IPC-Overhead und
    Prozesslebenszyklus-Verwaltung, ohne echten Isoliationsgewinn.
  - *Synchrones Laden* — verworfen: blockiert die UI, verletzt NFR-PERF-001.
- **Consequences:** Cancellation muss innerhalb des Parsers sauber durchgreifen
  (keine halboffenen Dateihandles); Tests müssen Abbruch in verschiedenen
  Indexierungsständen abdecken.

### ADR-005 — Whitelist-Sanitizer + Qt Rich Text statt WebEngine

- **Status:** akzeptiert
- **Date:** 2026-12-13
- **Requirements addressed:** FR-MAIL-002, 004; FR-IF-SW-003; NFR-SEC-003,
  NFR-PERF-003; UC-002
- **Context:** HTML-Mails müssen formatiert dargestellt werden, ohne dass
  aktiver Inhalt ausgeführt oder ferne Ressourcen geladen werden (NFR-SEC-003).
- **Decision:** Ein Whitelist-Sanitizer in Rust normalisiert den HTML-Rumpf;
  die Darstellung erfolgt über Qt Rich Text (QTextBrowser), keine
  WebEngine-/Chromium-Komponente.
- **Options considered:**
  - *Qt WebEngine* — verworfen: Script-Ausführung und Netzwerk-Laden sind
    Kernfunktionen dieser Engine; NFR-SEC-003 wäre nur durch Abschalt-
    Konfiguration erfüllt, und Chromium kostet deutlich RAM (NFR-PERF-003).
  - *Nur Plaintext* — verworfen: FR-MAIL-002 verlangt formatierte Darstellung.
- **Consequences:** Eingeschränkte CSS-/Layout-Treue gegenüber echten Mail-
  Clients; dafür deterministische Sicherheit. Für Anhänge gilt dasselbe Prinzip:
  nur mitgelieferte Renderfähigkeit (Bild, Text), kein Aufruf externer
  Anwendungen (FR-ATT-003, UC-003).

### ADR-006 — Rust-Core und Qt-UI über schlanke C-ABI

- **Status:** akzeptiert
- **Date:** 2026-12-13
- **Requirements addressed:** FR-IF-UI-001, 002; NFR-USE-002, NFR-COMP-001
- **Context:** Der Parser/Index/Export-Stack ist Rust, die Desktop-UI Qt (C++).
  Beide müssen zusammenarbeiten, ohne dass die UI Geschäftslogik enthält.
- **Decision:** Eine bewusst kleine C-ABI-Bindungsschicht: die UI ruft wenige,
  stabile Funktionen des Rust-Cores; die Bindung enthält keine Logik.
- **Options considered:**
  - *rust-qt-Crate* — verworfen: Bindungsqualität und Langzeitpflege riskant
    für ein Produkt mit Plattform-Garantie.
  - *Pure-Rust-UI* — verworfen: native Desktop-UX (FR-IF-UI-001/002,
    Tastaturbedienung NFR-USE-002) ist mit Qt sicherer abgedeckt.
- **Consequences:** Zwei Sprachwelten bedeuten Build-Komplexität; die Bindung
  ist der dünnste Punkt und wird daher explizit unit-getestet.

### ADR-007 — Installer und portable Binaries, kein Auto-Update

- **Status:** akzeptiert
- **Date:** 2026-12-13
- **Requirements addressed:** FR-IF-COM-001; NFR-SEC-001, NFR-SEC-004,
  NFR-REL-001, NFR-COMP-001
- **Context:** distribution ist eine Architekturfrage: Auto-Update bedeutet
  permanente Netzwerkabhängigkeit und zusätzliche Angriffsfläche.
- **Decision:** Windows: EXE/MSI; Ubuntu LTS: .deb und AppImage. Updates
  erfolgen manuell über neue Installationsartefakte. macOS wird nicht vor v2
  gebaut.
- **Options considered:**
  - *Auto-Update-Service* — verworfen: direkt konträr zu NFR-SEC-001/004.
  - *Flatpak/Snap zusätzlich* — zurückgestellt: erhöht Packaging-Aufwand ohne
    FR-Beleg.
- **Consequences:** Zwei Build-Pipelines mit plattformspezifischen Tests;
  Nutzer müssen Updates selbst einspielen; der Update-Weg ist in Hilfe/About zu dokumentieren
  (FR-SET-004 deckt nur die Kurzanleitung - Update-Doku als eigene FR nachtragen).

### ADR-008 — Teststrategie: Coverage-Gate im Parser-Core + dünne E2E-Suite

- **Status:** akzeptiert (Tooling mit Vorbehalt, siehe Consequences)
- **Date:** 2026-12-13
- **Requirements addressed:** NFR-MNT-001 (≥ 80 % Coverage Parser-Kern);
  NFR-REL-002 (Robustheit gegen defekte PSTs)
- **Context:** Der Parser-Core ist der risikoreichste, nicht visuell prüfbare
  Teil des Systems. NFR-MNT-001 verlangt eine messbare Coverage für den
  Parser-Kern.
- **Decision:** Unit-Tests mit dem Standard-Runner des Rust-Crates
  (`cargo test`), Coverage-Messung über `cargo-llvm-cov` und ein
  CI-Gate von ≥ 80 % auf dem Parser-Crate; Qt-seitige Unit-Tests mit QTest;
  E2E als Qt-getriebene Integrations-Journeys gegen das reale Binary mit
  PST-Fixtures.
- **Options considered:**
  - *Tarpaulin als Coverage-Tool* — Alternative, aber llvm-cov ist der
    gegenwärtige Standard im Rust-Ökosystem.
  - *Playwright o. Ä. für E2E* — ungeeignet: native Qt-Widgets, kein Browser.
- **Consequences:** Das Gate erzwingt Testdisziplin genau dort, wo Fehler am
  teuersten sind. **Ehrlicher Vorbehalt:** die Tool-Auswahl konnte in dieser
  Umgebung nicht live verifiziert werden (kein Netzwerkzugriff für
  Recherche). Die genannten Tools sind die gängigen Ökosystem-Standards; bei
  Scaffolding des Projekts sind Versionen und Verfügbarkeit ausdrücklich
  zu prüfen — die Entscheidung selbst (Gate auf Parser-Core) bleibt davon
  unberührt.

---

## 10. Non-functional Requirements → Mechanism

| NFR | Ziel | Architektonischer Mechanismus | ADR |
| :--- | :--- | :--- | :--- |
| NFR-PERF-001 | Erste Ordneransicht ≤ 5 s bei 5 GB | Struktur-Read vor Indexierung; chunked Indexing im Hintergrund | 002, 003, 004 |
| NFR-PERF-002 | Indexierung ≤ 1 min/GB | Streaming-Parser in Rust, kein Voll-Read der Röpfe | 002, 004 |
| NFR-PERF-003 | ≤ 1 GB Zusatz-RAM | Metadaten-Index in SQLite; Bodies on-demand aus der Datei | 003, 004, 005 |
| NFR-PERF-004 | Detailansicht ≤ 1 s | Offset-Lookup im Index, direkter Range-Read der PST | 003 |
| NFR-PERF-005 | Suche ≤ 2 s bei 100k Mails | Indizierte Metadaten-Suche statt Scan | 003 |
| NFR-SEC-001 | Keine ausgehenden Verbindungen | Monolith ohne Netzwerk-Schicht; keine Auto-Update-Komponente | 001, 005, 007 |
| NFR-SEC-002 | Daten verlassen den Rechner nur per Export/Download | Single Write Path in Export-/Download-Modul | 001 |
| NFR-SEC-003 | PST-Inhalt wird nie als Code ausgeführt | Whitelist-Sanitizer + QTextBrowser, keine Script-Engine | 005 |
| NFR-SEC-004 | Keine Telemetrie | Keine Reporting-Komponente im Build | 001 |
| NFR-REL-001 | Voll offline lauffähig | Bundled Qt, embedded SQLite, nichts wird zur Laufzeit nachgeladen | 001, 007 |
| NFR-REL-002 | Kein Absturz bei defekter PST | Fehler als Ergebniswert auf Parser-Grenze; Fixture-Korpus | 002, 008 |
| NFR-REL-003 | Lokales Log | Strukturierter Log im App-Datenverzeichnis | 001 |
| NFR-USE-002 | Tastaturbedienung der Kernoperationen | Qt-UI mit Shortcut-Schicht über Core-APIs | 006 |
| NFR-COMP-001 | Win 10+ und Ubuntu LTS | Zwei Build-Pipelines, plattformspezifische Tests | 001, 006, 007 |
| NFR-COMP-002 | Funktioniert ohne Outlook | Eigener Parser, keine Microsoft-Bibliotheken | 002 |
| NFR-MNT-001 | ≥ 80 % Coverage Parser-Kern | CI-Coverage-Gate auf dem Parser-Crate | 002, 008 |

NFR-USE-001 (niedrige Einstiegshürde) wird nicht hier, sondern in der
UX-Grundlagen-Phase beantwortet und bleibt im RTM entsprechend offen.

---

## 11. Risiken

| Risiko | Auswirkung | Mitigation |
| :--- | :--- | :--- |
| **Reverse-Engineering von MS-PST** — die Spezifikation ist lückenhaft; reale Dateien weichen ab (ältere Outlook-Versionen, exotische Encodings) | Nicht lesbare Mails, falsche Zähler, falsche Anhänge | Fixture-Korpus aus echten PSTs verschiedener Versionen; Coverage-Gate (NFR-MNT-001); Degradation als Ergebniswert, nie als Crash |
| **Rust↔Qt-Bindung** — die C-ABI-Schicht ist der dünnste und am wenigsten getestete Teil | Subtile Speicher- oder ABI-Fehler über Modulgrenzen hinweg | Bewusst kleine Bindungsfläche; dedicated Unit-Tests; keine Logik in der Bindung |
| **RAM-Obergrenze 1 GB bei 5-GB-Dateien** | Index-DB und Buffer könnten die Grenze überschreiten | Chunked Indexing, keine Body-Duplikate, SQLite statt In-Memory-Index; Messung als Teil der Performance-Tests |
| **Eingeschränkte Vorschau-Treue** (Qt Rich Text statt voller HTML-Engine, PDF nur mit mitgelieferter Renderfähigkeit) | Nutzer erwartet Outlook-ähnliche Darstellung | Klare Kommunikation der Grenzen in Hilfe/About; Plaintext-Fallback; FR-ATT-004 (nur Download für nicht previewbare Typen) |
| **Kein Auto-Update** | Veraltete Installationen bleiben in Nutzung | Versionsanzeige in About; manueller Update-Weg muss als eigene FR nachgetragen werden (FR-SET-004 deckt nur die Kurzanleitung) |
| **Tooling-Annahmen nicht live verifiziert** (ADR-008) | Coverage-/Test-Tools könnten nicht verfügbar oder veraltet sein | Expliziter Verifikations-Schritt beim Scaffolding; Entscheidung (Gate auf Parser-Core) ist tool-unabhängig |

---

## 12. Glossary

| Begriff | Bedeutung im Projekt |
| :--- | :--- |
| **MS-PST / PST** | Proprietäres Outlook-Mail-Container-Format, das die App liest (read-only) |
| **Parser-Core** | Rust-Modul, das die PST-Struktur liest und Mails/Anhänge extrahiert |
| **Index** | SQLite-Datenbank mit Metadaten aller indizierten Mails (kein Mail-Rumpf) |
| **Indexing-Worker** | In-process async Task, der chunked indexiert und abbrechbar ist |
| **Sanitizer** | Whitelist-basierte HTML-Normalisierung vor der Darstellung |
| **Chunk** | Portion von Mails, die in einem Indexierungsschritt verarbeitet wird (> 100 Mails pro Listenseite, FR-BROW-005) |
| **Fixture-Korpus** | Sammlung echter und absichtlich defekter PST-Dateien für Tests |
| **Binding-Layer** | Schlanke C-ABI-Schicht zwischen Rust-Core und Qt-UI |
| **Single Write Path** | Prinzip, dass Schreibzugriffe auf das Dateisystem ausschließlich im Export-/Download-Modul stattfinden |
