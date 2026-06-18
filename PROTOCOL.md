# Autoterm 2D — Protokoll-Byte-Map (konsolidiert)

> Verlässliche Referenz **für genau die 2D-Variante**, abgeleitet aus den Logs in diesem
> Ordner und abgeglichen mit den dokumentierten Specs (schlussdienst.net Planar 2D +
> grimoire314 Reverse-Engineering). Wo Logs und Doku abweichen, gilt **das Log**.
>
> Notation: alle Werte **hexadezimal**. „Display" = Bedienpanel → Heizer, „Heater" = Heizer → Display.

---

## 1. Frame-Format

```
AA | SRC | LEN | 00 | CMD | NUTZDATEN[LEN] | CRC_LO | CRC_HI
```

| Feld   | Größe | Bedeutung                                              |
|--------|-------|--------------------------------------------------------|
| `AA`   | 1     | Startbyte / Präambel                                   |
| `SRC`  | 1     | `03` = Display→Heizer (Anfrage), `04` = Heizer→Display |
| `LEN`  | 1     | Anzahl Nutzdatenbytes (nach `CMD`)                     |
| `00`   | 1     | konstant (Message-ID High)                             |
| `CMD`  | 1     | Befehl / Nachrichtentyp                                |
| Daten  | LEN   | befehlsabhängig                                        |
| CRC    | 2     | **CRC16-MODBUS**, über alle Bytes ab `AA` bis vor CRC  |

- Halb-Duplex, strikt Request → Response.
- Polling ca. 1×/Sekunde (Mix aus `0x11`, `0x02`, `0x0F`).
- UART: **5 V**, beim ESP Pegelwandler auf 3,3 V nötig.
- CRC16-MODBUS, Ergebnis little-endian (LO vor HI) angehängt.

---

## 2. Befehlssatz (CMD)

| CMD   | Richtung            | Funktion                              | Beleg (Log)                          |
|-------|---------------------|---------------------------------------|--------------------------------------|
| `01`  | Display (len 6)     | **Heizer STARTEN** (Mode/Temp/Power)  | `AA,3,6,0,1,FF,FF,4,F,0,5`           |
| `02`  | Display             | **Settings**: len0 = lesen, len6 = setzen | `AA,3,0,0,2` / `AA,3,6,0,2,FF,FF,2,1E,0,5` |
| `03`  | Display (len 0)     | **AUS / Abschalten** (Heizen & Lüften)| `AA,3,0,0,3`                         |
| `04`  | Display (len 0/5)   | Init / Verbindungsaufbau              | `AA,4,5,0,4,18,7A,xx,xx,xx`           |
| `06`  | Display (len 5)     | Geräte-/Versionsinfo (nur Startup)    | `AA,4,5,0,6,2,1,7,3,3`               |
| `0F`  | Display (len 0)     | **Status abfragen** → 19-Byte-Antwort | `AA,3,0,0,F`                         |
| `11`  | Display (len 1)     | **Panel-Temperatur** melden (Echo)    | `AA,3,1,0,11,12`                     |
| `23`  | Display (len 4)     | **Nur-Lüften** / Lüfterstufe setzen   | `AA,3,4,0,23,FF,FF,6,F`              |

> **Doku-Konflikt gelöst:** `0x03` ist **Abschalten** (nicht „Ventilation" wie bei grimoire314).

---

## 3. Settings-Payload (CMD `0x01` Start & `0x02` Set, jeweils LEN 6)

```
FF FF | MODE | TEMP | VENT | POWER
```

| Pos | Feld   | Werte (beobachtet)                                              |
|-----|--------|----------------------------------------------------------------|
| 0–1 | `FF FF`| konstant                                                       |
| 2   | MODE   | `01`=nach Heizer-Temp · `02`=nach Panel-Temp · `03`=nach Luft · `04`=Power-Stufe |
| 3   | TEMP   | Solltemperatur °C (Log: `11`→`1E` = 17→30 °C beim Verstellen)  |
| 4   | VENT   | im Log `00` (Doku nennt `01`=An/`02`=Aus — bei 2D abweichend)  |
| 5   | POWER  | Leistungsstufe `0`–`9` (Log: `5`)                              |

## 4. Ventilations-Payload (CMD `0x23`, LEN 4)

```
FF FF | STUFE | 0F
```

| Stufe (Log) | Bedeutung           | Datei                |
|-------------|---------------------|----------------------|
| `05`        | nur lüften (Basis)  | nur lüften.txt       |
| `06`        | ~70 %               | lüfter auf 70 pro.txt|
| `07`        | ~80 %               | lüfter auf 80pro.txt  |

---

## 5. Status-Antwort (CMD `0x0F`) — 19 Nutzdatenbytes

Frame: `AA 04 13 00 0F  P0..P18  CRC_LO CRC_HI`

`P` = Payload-Index (P0 = erstes Byte nach CMD). „Abs." = absolute Byteposition im Frame
(so zählt die Doku: Abs = P + 5).

| P  | Abs | Feld                          | Skalierung / Enum                                   | Sicherheit |
|----|-----|-------------------------------|-----------------------------------------------------|------------|
| **P0** | 5  | **Hauptmodus** ⭐            | `0`=Standby · `1`=Zündung · `2`=Heizen · `3`=Abschalt./Lüften · `4`=Nachlauf/Abkühlen | **hoch** (nur im 2D, undokumentiert) |
| P1 | 6   | Submodus / aktive CMD-ID      | beim Lüften = `23`; im Heizen Zählwert 0→1→2→4       | mittel |
| P2 | 7   | (Reserved)                    | konstant `00`                                       | —      |
| P3 | 8   | Panel-/Referenztemperatur     | folgt `0x11`-Wert (Log: 18→10)                      | niedrig (Funktion unklar) |
| P4 | 9   | (Reserved)                    | konstant `7F`                                       | —      |
| P5 | 10  | (Reserved)                    | konstant `00`                                       | —      |
| **P6** | 11 | **Bordspannung**            | Wert × 0,1 V  (`80`=12,8 V; Log 11,6–13,1 V)        | **hoch** ✓ Doku |
| P7 | 12  | (Reserved)                    | konstant `01`                                       | —      |
| **P8** | 13 | **Wärmetauscher-/Kerntemp.**| °C direkt (Log 37→158 °C)                           | **hoch** ✓ Doku |
| **P9** | 14 | **Betriebszustand**         | `0`=aus · `1`=start/heizen · `4`=Übergang Abschalt. · `5`=Abschalten · `8`=Lüften | hoch ✓ Doku (4≠„running" bei 2D!) |
| P10| 15  | (Reserved)                    | konstant `00`                                       | —      |
| **P11**| 16 | **Verbrennungsgebläse Soll**| (Log Plateau `46`)                                  | hoch ✓ Doku |
| **P12**| 17 | **Verbrennungsgebläse Ist** | (Log `45`–`47`)                                     | hoch ✓ Doku |
| P13| 18  | Pumpe High-Byte (16-bit mit P14) | meist `00`                                     | mittel |
| **P14**| 19 | **Kraftstoffpumpe**         | Wert × 0,01 Hz (`96`=1,50 Hz; `4B`=0,75 Hz)         | **hoch** ✓ grimoire (≠ schlussdienst „Lüfterleistung") |
| P15| 20  | Glüh High-Byte (16-bit mit P16)  | meist `00`                                     | mittel |
| P16| 21  | Glühkerze/Flamme (= P14-Spiegel)?| im Heizen = P14-Wert; beim Kühlen `00`         | niedrig |
| **P17**| 22 | **Glühkerze (Zündung)**     | hoch beim Zünden → `0` bei Volllast                 | hoch ✓ Doku (qualitativ) |
| P18| 23  | (Reserved)                    | konstant `60`                                       | —      |

⭐ = wichtigstes Feld für die Zustandsanzeige.

---

## 6. Referenz-Frames aus den Logs

```
Standby:    AA,4,13,0,F, 0,1,0,12,7F,0,83,1,25,0,0,0,0,0,0,0,0,0,60, ..   (P0=0)
Zündung:    AA,4,13,0,F, 1,0,0,12,7F,0,82,1,29,1,0,17,1B,0,0,0,0,0,60, ..  (P0=1)
Heizen:     AA,4,13,0,F, 2,4,0,A,7F,0,80,1,98,1,0,46,46,0,96,0,96,0,60, .. (P0=2, Temp 0x98=152, Pumpe 1,5Hz)
Abschalten: AA,4,13,0,F, 3,0,0,C,7F,0,7F,1,A1,4,0,46,46,0,96,0,96,0,60, .. (P0=3, P9=4)
Abkühlen:   AA,4,13,0,F, 4,0,0,D,7F,0,74,1,A2,5,0,46,47,0,0,0,0,35,60, ..  (P0=4, P9=5, Flamme aus)
Lüften:     AA,4,13,0,F, 3,23,0,12,7F,0,83,1,24,8,0,41,42,0,0,0,0,0,60, .. (P9=8, P1=0x23)
```

---

## 7. Offene Punkte / zu verifizieren

### Protokoll-Struktur

1. **P3 (Byte 8)** — Funktion unklar (sinkt über die Session). Ansaug-/Gehäusetemp prüfen.
2. **P4=`7F`, P7=`01`, P18=`60`** — als Konstanten/Reserved bestätigen oder Bedeutung finden.
3. **P9-Enum** — `4` vs `1` im Dauerbetrieb gegen weitere Captures gegenprüfen.
4. **P13:P14 / P15:P16** als 16-bit-Paare (Soll/Ist Pumpe bzw. Glüh) verifizieren.

### Settings-Payload (CMD `0x02`)

5. **VENT-Feld (Byte[4])** — im Handbuch (PU-27) als eigenständige Einstellung dokumentiert
   (`-`=modulierend, `+`=zyklisch abschalten). In **allen Captures ist Byte[4]=`00`**; wir haben
   keine Aufzeichnung mit aktiv gesetztem Ventilation-Flag. Konkrete Fragen:
   - Ist `01`=an / `00`=aus die korrekte Kodierung, oder gibt es andere Werte?
   - Wird das Flag auch im Start-Frame (CMD `0x01`) mitgesetzt?
   - ⚠️ Die aktuelle ESPHome-Implementierung schreibt den Wert an Byte[4] — ungetestet.
   - **Benötigt:** Sniffer-Log, bei dem im PU-27-Display der Ventilation-Schalter umgelegt wird.

6. **Byte[0:1] = `FF FF` im Settings-/Start-Frame** — die 5D-Dokumentation nennt diese Bytes
   „Work time (uint16 BE, Minuten)". Bei der Air 2D sind sie immer `FF FF`. Bedeutung unklar:
   - Werden sie von der Air 2D ignoriert (Don't-care)?
   - Entspricht `FF FF` = 65535 min = „unbegrenzte Laufzeit"?
   - Oder ist die Interpretation bei Air 2D grundsätzlich anders?

### Keepalive (CMD `0x11`)

7. **Wert des Panel-Temp-Frames relevant?** — Bestätigt: CMD `0x11` muss jede Polling-Runde
   gesendet werden, sonst bleibt die Air 2D in „Ignition" hängen (reproduziert). Offen:
   - Spielt der gesendete Temperaturwert eine Rolle für das Heizverhalten
     (z. B. bei Modus „By T panel")?
   - Bei fehlendem Intake-Sensor sendet die Komponente derzeit `20` als Fallback — vertretbar?

### Implementierungs-Status

8. **send_settings_air2d() via CMD `0x02`** — Schreibpfad (Panel sendet 6-Byte-Payload) ist in
   der Komponente implementiert, aber bisher **nicht mit echtem Gerät getestet**. Der Heizer
   quittiert Settings-Frames in den Captures nicht explizit; unklar ob er den Wert übernimmt
   oder nur ACK-lest.
   - **Benötigt:** Sniffer-Log nach Änderung einer Einstellung über ESPHome, Status-Echo prüfen.

---

## 8. Quellen

- schlussdienst.net — `html/planar-2d-protocol.md`
- grimoire314.wordpress.com — „Autoterm/Planar diesel heater reverse engineering (part 2)"
- prclm/AutotermHeaterController (Python-Referenz)
- daoudeddy/cdh-esphome (UART-ESPHome-Vorbild)
- Eigene Logs (dieser Ordner): heater start, startup, heizen bis warm, cooling down,
  temp von 20 auf 30, nur lüften (+ stoppen), lüfter 70/80, panel temp, settings
