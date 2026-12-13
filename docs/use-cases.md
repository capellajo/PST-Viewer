# Use Cases — PST Viewer

> Source: docs/srs.md (v0.2, EARS) · Last updated: 2026-12-13
> Actors: **Nutzer** (Primärakteur — Privatarchiv-Besitzer, wenig technisch) und
> **Technisch versierter Nutzer** (Sekundärakteur, dieselbe Person mit Expertise; unterscheidet sich nur in den Zusatzflüssen).
> Das Dateisystem wird als externer Akteur nicht separat modelliert — es ist die Umgebung, in der die App agiert.

---

## Area 1 — Dateiöffnung & Browsen

### UC-001: Eine PST-Datei öffnen und die Ordnerstruktur durchsuchen

- **ID:** UC-001
- **Actors:** Nutzer (primär)
- **Description:** Der Nutzer öffnet eine lokal gespeicherte Outlook-PST-Datei und sieht, welche Ordner darin enthalten sind, ohne dass Outlook installiert sein muss.
- **Preconditions:** Die App ist installiert; die PST-Datei liegt auf einem lokalen Datenträger und ist nicht verschlüsselt bzw. passwortgeschützt.
- **Postconditions (success):** Die Ordnerstruktur ist sichtbar, die Maillisten werden (ggf. noch laufend) indiziert; die Datei bleibt unverändert.
- **Traces to:** FR-FILE-001, FR-FILE-002, FR-FILE-003, FR-FILE-004, FR-FILE-005, FR-FILE-006, FR-FILE-007, FR-FILE-008, FR-FILE-009, FR-BROW-001, FR-BROW-002, FR-BROW-003, FR-BROW-004, FR-BROW-005, FR-BROW-006, FR-BROW-007, FR-BROW-008, FR-IF-UI-001, FR-IF-UI-002, FR-IF-SW-001, NFR-PERF-001, NFR-PERF-002, NFR-PERF-003, NFR-REL-002, NFR-COMP-002, NFR-USE-001

**Main success scenario**
1. Nutzer startet die App (Erststart zeigt eine leere Startansicht mit Hinweis auf die Dateiwahl).
2. Nutzer wählt eine PST-Datei über den Datei-Dialog oder per Drag & Drop auf das App-Fenster.
3. System prüft, ob die Datei eine strukturiert lesbare PST-Datei ist.
4. System liest die Ordnerstruktur und zeigt den Ordnerbaum mit verschachtelten Ordnern und Mailzählern.
5. System startet die Indexierung im Hintergrund und zeigt den Fortschritt; bereits gelesene Ordner sind sofort sichtbar.
6. Nutzer wählt einen Ordner; System zeigt die Mailliste mit Absender, Betreff, Datum, Lesestatus und Anhang-Indikator.
7. Nutzer setzt ein Sortierkriterium (Datum, Absender, Betreff, auf-/absteigend); System sortiert die Liste neu.
8. Mailliste und Zähler werden aktualisiert, sobald weitere Mails indiziert sind; bei Ordnern mit mehr als 100 Mails wird die Liste schrittweise nachgeladen.

**Alternate flows**
- 2a. Es ist bereits eine PST-Datei geöffnet → System schließt die aktuelle Datei, leitet Baum und Listen ([FR-BROW-008]) und öffnet die neue Datei.
- 4a. Der Ordner enthält keine Mails → System zeigt eine Empty-State-Meldung statt einer leeren Fläche ([FR-BROW-006]).
- 5a. Indexierung läuft noch → Maillisten und Zähler wachsen sichtbar während des Browsens ([FR-BROW-004]).
- 6a. Nutzer möchte den zuletzt geöffneten PST erneut öffnen → System bietet ihn beim nächsten Start an ([FR-SET-005]).

**Exception flows**
- 3a. Die Datei ist keine PST-Datei oder strukturell nicht lesbar → System zeigt eine verständliche Fehlermeldung, bricht das Laden ab und bleibt stabil ([FR-FILE-003], [NFR-REL-002]).
- 3b. Die Datei ist verschlüsselt oder passwortgeschützt → System meldet, dass dieser Dateityp nicht unterstützt wird ([FR-FILE-004]).
- 3c. Die Datei ist trunciert oder teilweise beschädigt → System liest den recoverbaren Teil, zeigt ihn und markiert die Datei als "teilweise beschädigt" ([FR-FILE-005], [NFR-REL-002]).
- 3d. Die Datei ist nicht zugreifbar (fehlt, keine Berechtigung, durch anderen Prozess gesperrt) → System zeigt eine Fehlermeldung mit Nennung der Ursache ([FR-FILE-008]).
- 4b. Die Datei enthält keine gültige Ordnerstruktur → System zeigt einen appropriate Empty-/Fehlerzustand ([FR-BROW-007]).
- 5b. Nutzer bricht das Laden ab → System stoppt die Indexierung und gibt alle Ressourcen der Datei frei ([FR-FILE-009]).

```mermaid
graph LR
    user(["Nutzer"])

    subgraph system["PST Viewer"]
        uc1(("PST-Datei öffnen"))
        uc2(("Ordnerstruktur browsen"))
        uc3(("Mailliste sortieren"))
        uc4(("Laden abbrechen"))
    end

    user --> uc1
    user --> uc2
    user --> uc3
    user --> uc4
    uc1 -.->|"«include»"| uc2
    uc2 -.->|"«extend»"| uc4
```

---

## Area 2 — E-Mail-Ansicht

### UC-002: Eine E-Mail sicher lesen (HTML, Plaintext oder Rohquelle)

- **ID:** UC-002
- **Actors:** Nutzer (primär), technisch versierter Nutzer (Rohquelle)
- **Description:** Der Nutzer öffnet eine Mail aus einer Liste und liest ihren Inhalt, ohne dass aktiver HTML-Code ausgeführt wird.
- **Preconditions:** Eine PST-Datei ist geladen; die Mail ist indiziert bzw. lesbar; der Nutzer hat sie in der Mailliste ausgewählt.
- **Postconditions (success):** Die Detailansicht zeigt Absender, Empfänger, Datum/Uhrzeit, Betreff und Rumpf; die Mail ist als gelesen markiert.
- **Traces to:** FR-MAIL-001, FR-MAIL-002, FR-MAIL-003, FR-MAIL-004, FR-MAIL-005, FR-MAIL-006, FR-MAIL-007, FR-IF-UI-001, FR-IF-SW-003, NFR-SEC-003, NFR-PERF-004, FR-SET-003

**Main success scenario**
1. Nutzer wählt eine Mail in der Mailliste (auch per Tastatur-Navigation).
2. System öffnet die Detailansicht mit Absender, Empfänger(n), Datum/Uhrzeit, Betreff und Rumpf.
3. System rendert einen HTML-Rumpf formatiert und blockiert aktive Inhalte (Skripte, Laden entfernter Ressourcen).
4. System zeigt Lesestatus und Anzahl der Anhänge.
5. Nutzer kann auf Plaintext-Ansicht umschalten; System zeigt den Rumpf als Klartext.

**Alternate flows**
- 3a. Nutzer verlangt die Rohquelle (technisch versierter Nutzer) → System zeigt den nicht gerenderten Message-Quelltext ([FR-MAIL-006]).
- 5a. Mail wurde bereits gelesen → Lesestatus wird entsprechend angezeigt ([FR-MAIL-005]).

**Exception flows**
- 3b. HTML-Rumpf kann nicht gerendert werden → System fällt auf Plaintext zurück und weist auf den Fallback hin ([FR-MAIL-004]).
- 4a. Mail hat keinen lesbaren Rumpf → System zeigt einen Hinweis statt einer leeren Ansicht ([FR-MAIL-007]).
- 2a. Detailansicht einer bereits indizierten Mail dauert länger als 1 s → Verstoß gegen [NFR-PERF-004]; die App bleibt trotzdem bedienbar.

```mermaid
graph LR
    user(["Nutzer"])
    powerUser(["Technisch versierter Nutzer"])

    subgraph system["PST Viewer"]
        uc2(("E-Mail lesen"))
        uc2a(("Plaintext-Ansicht"))
        uc2b(("Rohquelle anzeigen"))
        uc3(("Anhang ansehen"))
    end

    user --> uc2
    user --> uc2a
    powerUser --> uc2b
    uc2 --> uc3
    uc2 -.->|"«include»"| uc2a
    uc2 -.->|"«extend»"| uc2b
```

---

## Area 3 — Anhang-Handling

### UC-003: Einen Anhang ansehen oder herunterladen

- **ID:** UC-003
- **Actors:** Nutzer (primär)
- **Description:** Der Nutzer betrachtet Anhänge einer Mail in der Vorschau oder sichert sie lokal, ohne die PST-Datei zu verändern.
- **Preconditions:** Eine Mail ist in der Detailansicht geöffnet; der Anhang ist in der PST lesbar.
- **Postconditions (success):** Die Vorschau ist im Viewer sichtbar, oder die Datei liegt am vom Nutzer gewählten Zielort; die PST bleibt unverändert.
- **Traces to:** FR-ATT-001, FR-ATT-002, FR-ATT-003, FR-ATT-004, FR-ATT-005, FR-FILE-006, FR-IF-SW-002, FR-IF-SW-003, NFR-SEC-002, NFR-SEC-003

**Main success scenario**
1. System listet alle Anhänge der geöffneten Mail mit Name, Dateityp und Größe.
2. Nutzer wählt einen Anhang (Bild, PDF oder Text).
3. System rendert die Vorschau mit der vom Viewer mitgelieferten (gebündelten) Renderfähigkeit — keine externe Anwendung wird gestartet.
4. Alternativ wählt der Nutzer "Herunterladen" und gibt ein Zielverzeichnis an.
5. System schreibt die Datei am Zielort und bestätigt den Schreibvorgang.

**Alternate flows**
- 2a. Dateityp ist nicht vorschau-bar (z. B. Audio, exotische Formate) → System bietet für diesen Anhang nur Download an ([FR-ATT-004]).
- 3a. Sehr große Anhänge → Vorschau wird durch Download ersetzt, um Speicher zu schonen (Implikation [FR-ATT-004]).

**Exception flows**
- 2b. Anhang ist beschädigt oder nicht lesbar → System zeigt eine Fehlermeldung für genau diesen Anhang; die Mail-Detailansicht bleibt nutzbar ([FR-ATT-005]).
- 4a. Zielort nicht beschreibbar / kein Speicherplatz → System meldet die Ursache; die PST wird nicht verändert ([FR-FILE-006], [FR-IF-SW-002], [NFR-SEC-003]).

```mermaid
graph LR
    user(["Nutzer"])

    subgraph system["PST Viewer"]
        uc3(("Anhang ansehen"))
        uc3a(("Vorschau rendern"))
        uc3b(("Anhang herunterladen"))
    end

    user --> uc3
    user --> uc3b
    uc3 --> uc3a
    uc3 -.->|"«extend»"| uc3b
```

---

## Area 4 — Suche & Filter

### UC-004: E-Mails suchen und filtern

- **ID:** UC-004
- **Actors:** Nutzer (primär)
- **Description:** Der Nutzer findet Mails in einem großen Archiv über Betreff- und Absendersuche sowie über Filter.
- **Preconditions:** Mindestens eine PST-Datei ist geladen; der Index ist teilweise oder vollständig aufgebaut.
- **Postconditions (success):** Eine Ergebnisliste mit Betreff, Absender, Datum und Ordner wird angezeigt; eine Auswahl führt zur Detailansicht.
- **Traces to:** FR-SEARCH-001, FR-SEARCH-002, FR-SEARCH-003, FR-SEARCH-004, FR-SEARCH-005, FR-BROW-002, FR-MAIL-001, NFR-PERF-005, NFR-USE-001

**Main success scenario**
1. Nutzer gibt eine Suchanfrage im Suchfeld ein.
2. System sucht in Betreff und Absender aller indizierten Mails (Ergebnis innerhalb von 2 s bei bis zu 100.000 Mails).
3. System zeigt Treffer mit Betreff, Absender, Datum und enthaltenem Ordner.
4. Nutzer wählt einen Treffer; System öffnet die Detailansicht (UC-002).
5. Nutzer ergänzt einen Filter (Datumsbereich oder "hat Anhänge"); System begrenzt die Liste entsprechend.

**Alternate flows**
- 2a. Indexierung läuft noch → System sucht nur über indizierte Mails und zeigt den Vollständigkeitsstand des Index ([FR-SEARCH-003]).
- 3a. Filter auf einen einzelnen Ordner angewendet → Liste zeigt nur gefilterte Mails dieses Ordners ([FR-SEARCH-005]).

**Exception flows**
- 2b. Keine Mail passt zur Anfrage → System zeigt eine Empty-State-Meldung statt einer leeren Liste ([FR-SEARCH-004]).
- 2c. Index noch sehr klein → System weist darauf hin, dass die Suche vorläufig unvollständig ist ([FR-SEARCH-003]).

```mermaid
graph LR
    user(["Nutzer"])

    subgraph system["PST Viewer"]
        uc4(("E-Mails suchen"))
        uc4a(("Filter anwenden"))
        uc2(("E-Mail lesen"))
    end

    user --> uc4
    user --> uc4a
    uc4 --> uc2
    uc4 -.->|"«extend»"| uc4a
    uc4 -.->|"«include»"| uc2
```

---

## Area 5 — Export

### UC-005: E-Mails als EML oder MBOX exportieren

- **ID:** UC-005
- **Actors:** Nutzer (primär)
- **Description:** Der Nutzer schreibt Einzelnachrichten, Ordner oder das gesamte Archiv in Standardformate (.eml, .mbox) an einem selbst gewählten Ort.
- **Preconditions:** Eine PST-Datei ist geladen; der Exportzielort ist beschreibbar; das Dateisystem ist verfügbar.
- **Postconditions (success):** Die Exportdateien enthalten Header, Rumpf und Anhänge; die PST-Datei bleibt unverändert.
- **Traces to:** FR-EXP-001, FR-EXP-002, FR-EXP-003, FR-EXP-004, FR-EXP-005, FR-EXP-006, FR-EXP-007, FR-FILE-006, FR-IF-HW-001, FR-IF-SW-002, NFR-SEC-002, NFR-SEC-004

**Main success scenario**
1. Nutzer wählt eine Einzelmail, einen Ordner oder "gesamtes Archiv".
2. System fragt das Zielverzeichnis (und ggf. den Dateinamen) ab.
3. System schreibt für eine Einzelmail eine .eml-Datei; für einen Ordner eine .mbox-Datei; für das gesamte Archiv eine .mbox pro Ordner.
4. System schreibt Header, Rumpf und Anhänge in die Exportdateien.
5. Bei Massenexporten zeigt System den Fortschritt.
6. System bestätigt den Abschluss mit Anzahl der geschriebenen Dateien.

**Alternate flows**
- 3a. Zieldatei existiert bereits → System fragt vor dem Überschreiben oder erzeugt einen eindeutigen Dateinamen ([FR-EXP-007]).

**Exception flows**
- 2a. Pfad ungültig, kein Speicherplatz, keine Berechtigung → System zeigt eine Fehlermeldung mit Ursache und meldet, welche Items bereits geschrieben wurden ([FR-EXP-006]).
- 3b. Einzelne Mail kann nicht exportiert werden (beschädigt) → System fährt mit den übrigen Mails fort und listet die fehlgeschlagenen Items ([FR-EXP-006], [FR-FILE-006]).

```mermaid
graph LR
    user(["Nutzer"])
    fs(["Lokales Dateisystem"])

    subgraph system["PST Viewer"]
        uc5(("Export EML/MBOX"))
        uc5a(("Einzelmail exportieren"))
        uc5b(("Ordner exportieren"))
        uc5c(("Archiv exportieren"))
    end

    user --> uc5
    uc5 --> uc5a
    uc5 --> uc5b
    uc5 --> uc5c
    uc5 --> fs
    uc5 -.->|"«include»"| uc5a
```

---

## Area 6 — Einstellungen & Hilfe

### UC-006: Hilfe nutzen und Grundeinstellungen anpassen

- **ID:** UC-006
- **Actors:** Nutzer (primär), technisch versierter Nutzer
- **Description:** Der Nutzer orientiert sich im Programm, passt Darstellung und Bedienung an und stellt sicher, dass die Einstellungen beim nächsten Start erhalten bleiben.
- **Preconditions:** Die App ist installiert und gestartet.
- **Postconditions (success):** Die gewählten Einstellungen (Erscheinungsbild, ggf. Sprache in v2) sind persistent gespeichert; der Hilfe-Text ist erreichbar.
- **Traces to:** FR-SET-001, FR-SET-002, FR-SET-003, FR-SET-004, FR-SET-005, FR-SET-006, FR-SET-007, FR-IF-COM-001, FR-IF-UI-001, NFR-USE-001, NFR-USE-002, NFR-SEC-001, NFR-REL-003

**Main success scenario**
1. Nutzer startet die App; die deutschsprachige Oberfläche erscheint.
2. Nutzer öffnet den Hilfe-Menüpunkt; System zeigt eine kurze Anleitung (Datei öffnen, Ordner browsen, Mails lesen, exportieren).
3. Nutzer wechselt zwischen Light- und Dark-Mode.
4. Nutzer bedient Kernoperationen (Ordner wählen, Mail wählen, Detail öffnen, Export auslösen) per Tastatur.
5. System speichert die Einstellungen; beim nächsten Start werden sie angewendet und die zuletzt geöffnete PST wird zum Wiederöffnen angeboten.

**Alternate flows**
- 4a. Nutzer nutzt Maus statt Tastatur → beide Wege stehen gleichwertig zur Verfügung ([FR-SET-003]).

**Exception flows**
- 5a. Einstellungen können nicht gespeichert werden (fehlende Schreibrechte) → System arbeitet mit Defaults und weist in Hilfe/About darauf hin ([FR-SET-007]).
- 1a. Hilfe-Link zu externen Ressourcen → System öffnet ihn nur auf explizite Nutzeraktion; im Normalbetrieb gibt es keine ausgehenden Verbindungen ([FR-IF-COM-001], [NFR-SEC-001]).

```mermaid
graph LR
    user(["Nutzer"])
    powerUser(["Technisch versierter Nutzer"])

    subgraph system["PST Viewer"]
        uc6(("Hilfe & Einstellungen"))
        uc6a(("Hilfe anzeigen"))
        uc6b(("Appearance wechseln"))
        uc6c(("Letzte Datei erneut öffnen"))
    end

    user --> uc6
    user --> uc6a
    user --> uc6b
    powerUser --> uc6c
    uc6 -.->|"«include»"| uc6a
    uc6 -.->|"«extend»"| uc6b
    uc6 -.->|"«extend»"| uc6c
```

---

## Coverage check

| Area | FRs | Use cases |
| :--- | :--- | :--- |
| Dateiöffnung & Einlesung | FR-FILE-001..009 | UC-001 |
| Ordner- & Mail-Browsing | FR-BROW-001..008 | UC-001 |
| E-Mail-Ansicht | FR-MAIL-001..007 | UC-002 |
| Anhang-Handling | FR-ATT-001..005 | UC-003 |
| Suche & Filter | FR-SEARCH-001..005 | UC-004 |
| Export | FR-EXP-001..007 | UC-005 |
| Einstellungen & Hilfe | FR-SET-001..007 | UC-006 |
| Externe Interfaces | FR-IF-UI/HW/SW/COM-* | UC-001..UC-006 |

Alle 48 funktionalen FRs sind mindestens einem Use case zugeordnet; die 7 Interface-FRs sind in UC-001 bis UC-006 eingebettet.
